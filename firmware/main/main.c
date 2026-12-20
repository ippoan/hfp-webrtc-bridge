// 携帯 (HFP) <-> link (USB シリアル) をつなぐだけ。
// 着信には自動で出ない。PC から CMD_ANSWER が届いたときに応答する。
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "nvs_flash.h"

#include "hfp.h"
#include "link.h"

#define AUDIO_CHUNK (HFP_SAMPLE_RATE * 2 / 50) // 20 ms = 320 バイト

typedef struct {
    uint8_t len;
    uint8_t body[32]; // [0] = EV_*、続けて引数
} event_msg_t;

static QueueHandle_t s_events;

static void on_hfp_event(uint8_t event, const char *arg)
{
    event_msg_t m = {.len = 1, .body = {event}};
    if (arg) {
        size_t n = strnlen(arg, sizeof(m.body) - 1);
        memcpy(m.body + 1, arg, n);
        m.len += n;
    }
    xQueueSend(s_events, &m, 0);
}

static void on_frame(uint8_t type, const uint8_t *payload, size_t len)
{
    if (type == FRAME_AUDIO_DOWN) {
        hfp_audio_write(payload, len);
    } else if (type == FRAME_COMMAND && len >= 1) {
        hfp_command(payload[0]);
    }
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
    assert(s_events);
    // Bluetooth の起動のログも PC に届くよう、シリアルを先に始める
    ESP_ERROR_CHECK(link_start(on_frame));
    ESP_ERROR_CHECK(hfp_start(on_hfp_event));

    static uint8_t pcm[AUDIO_CHUNK];
    for (;;) {
        size_t n = hfp_audio_read(pcm, sizeof(pcm), 40);
        if (n) {
            link_send(FRAME_AUDIO_UP, pcm, n);
        }
        event_msg_t m;
        while (xQueueReceive(s_events, &m, 0)) {
            link_send(FRAME_EVENT, m.body, m.len);
        }
    }
}
