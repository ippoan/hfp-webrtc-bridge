// 携帯 (HFP) <-> link (USB シリアル) をつなぐだけ。
// 着信には自動で出ない。PC から CMD_ANSWER が届いたときに応答する。
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "nvs_flash.h"

#include "hfp.h"
#include "link.h"
#include "ota.h"

#define AUDIO_CHUNK (HFP_SAMPLE_RATE * 2 / 50) // 20 ms = 320 バイト
#define AUDIO_EXTRA (AUDIO_CHUNK / 2)          // 返事が遅れてたまっていたら、10 ms 分まで一緒に送る

typedef struct {
    uint8_t len;
    uint8_t body[96]; // [0] = EV_*、続けて引数。携帯 15 台分の MAC が入る
} event_msg_t;

static QueueHandle_t s_events;
static SemaphoreHandle_t s_reply; // PC から AUDIO_DOWN が届いた

static void on_hfp_event(uint8_t event, const void *arg, size_t len)
{
    event_msg_t m = {.len = 1, .body = {event}};
    if (len > sizeof(m.body) - 1) {
        len = sizeof(m.body) - 1;
    }
    if (len) {
        memcpy(m.body + 1, arg, len);
        m.len += len;
    }
    if (event == EV_HISTORY || event == EV_HISTORY_END) {
        link_send(FRAME_EVENT, m.body, m.len); // 一度に何十件も届くので、あふれないよう直接送る (通話中は読まない)
    } else {
        xQueueSend(s_events, &m, 0);
    }
}

static void on_frame(uint8_t type, const uint8_t *payload, size_t len)
{
    if (type == FRAME_AUDIO_DOWN) {
        hfp_audio_write(payload, len);
        xSemaphoreGive(s_reply);
    } else if (type == FRAME_COMMAND && len >= 1) {
        if (!ota_command(payload[0], payload + 1, len - 1, !hfp_busy())) {
            hfp_command(payload[0], payload + 1, len - 1);
        }
    } else if (type == FRAME_OTA_DATA) {
        ota_data(payload, len);
    }
}

// USB 変換チップは、PC からの書き込みの処理中に ESP32 からの受信を落とす。
// 前の AUDIO_UP への返事が届くのを待ってから次を送り、重ならないようにする。
// 返事をしない相手 (聞くだけ) は一度だけ待ち、次に AUDIO_DOWN が届くまで待たない。
static void send_audio(const uint8_t *pcm, size_t len)
{
    static bool replying;
    replying = xSemaphoreTake(s_reply, replying ? pdMS_TO_TICKS(60) : 0) == pdTRUE;
    link_send(FRAME_AUDIO_UP, pcm, len);
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    s_events = xQueueCreate(16, sizeof(event_msg_t));
    s_reply = xSemaphoreCreateBinary();
    assert(s_events && s_reply);
    // Bluetooth の起動のログも PC に届くよう、シリアルを先に始める
    ESP_ERROR_CHECK(link_start(on_frame));
    ota_init();
    ESP_ERROR_CHECK(hfp_start(on_hfp_event));

    static uint8_t pcm[AUDIO_CHUNK + AUDIO_EXTRA];
    for (;;) {
        size_t n = hfp_audio_read(pcm, AUDIO_CHUNK, 40);
        if (n) {
            n += hfp_audio_read(pcm + n, AUDIO_EXTRA, 0);
            send_audio(pcm, n);
        }
        event_msg_t m;
        while (xQueueReceive(s_events, &m, 0)) {
            link_send(FRAME_EVENT, m.body, m.len);
        }
    }
}
