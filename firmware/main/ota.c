#include "ota.h"

#include <string.h>

#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "hfp.h"
#include "link.h"

static const char *TAG = "ota";

#define CONFIRM_US (10LL * 60 * 1000 * 1000)

// ここは全部 link の受信タスクから呼ばれる (戻しの timer だけ別)
static const esp_partition_t *s_slot; // NULL なら更新中でない
static esp_ota_handle_t s_handle;
static uint32_t s_size, s_written;
static esp_timer_handle_t s_confirm_timer;

static void reply(uint8_t result)
{
    uint8_t body[6] = {EV_OTA, result};
    memcpy(body + 2, &s_written, sizeof(s_written)); // ESP32 は little endian
    link_send(FRAME_EVENT, body, sizeof(body));
}

static void stop(void)
{
    if (s_slot) {
        esp_ota_abort(s_handle);
        s_slot = NULL;
    }
}

static bool pending(void)
{
    esp_ota_img_states_t state;
    return esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
           state == ESP_OTA_IMG_PENDING_VERIFY;
}

static void confirm(void)
{
    if (pending()) {
        esp_timer_stop(s_confirm_timer);
        esp_ota_mark_app_valid_cancel_rollback();
        ESP_LOGI(TAG, "confirmed");
    }
}

static void send_version(void)
{
    const char *ver = esp_app_get_description()->version;
    uint8_t body[2 + sizeof(esp_app_get_description()->version)] = {EV_VERSION, pending()};
    size_t n = strnlen(ver, sizeof(body) - 2);
    memcpy(body + 2, ver, n);
    link_send(FRAME_EVENT, body, 2 + n);
}

static void begin(uint32_t size)
{
    stop(); // 前の更新が途中で止まっていたら捨てる
    confirm(); // 確定待ちのままでは次を書けない。PC と話せているので今の版は動いている
    s_size = size;
    s_written = 0;
    const esp_partition_t *slot = esp_ota_get_next_update_partition(NULL);
    if (!slot || size == 0 || size > slot->size) {
        reply(OTA_ERR_SIZE);
    } else if (esp_ota_begin(slot, OTA_WITH_SEQUENTIAL_WRITES, &s_handle) != ESP_OK) {
        reply(OTA_ERR_WRITE);
    } else {
        s_slot = slot;
        reply(OTA_READY);
    }
}

void ota_data(const uint8_t *payload, size_t len)
{
    uint32_t offset;
    if (!s_slot || len <= sizeof(offset)) {
        reply(OTA_ERR_STATE);
        return;
    }
    memcpy(&offset, payload, sizeof(offset));
    len -= sizeof(offset);
    if (offset != s_written) { // 返事が PC に届かず送り直された。今の位置を教える
        reply(OTA_ACK);
        return;
    }
    if (len > s_size - s_written || esp_ota_write(s_handle, payload + sizeof(offset), len) != ESP_OK) {
        stop();
        reply(OTA_ERR_WRITE);
        return;
    }
    s_written += len;
    if (s_written < s_size) {
        reply(OTA_ACK);
        return;
    }
    const esp_partition_t *slot = s_slot;
    s_slot = NULL; // esp_ota_end は失敗しても handle を片付ける
    if (esp_ota_end(s_handle) != ESP_OK || esp_ota_set_boot_partition(slot) != ESP_OK) {
        reply(OTA_ERR_VERIFY);
        return;
    }
    reply(OTA_DONE);
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
}

bool ota_command(uint8_t cmd, const uint8_t *arg, size_t len, bool can_start)
{
    uint32_t size;
    switch (cmd) {
    case CMD_VERSION:
        send_version();
        return true;
    case CMD_OTA_CONFIRM:
        confirm();
        send_version();
        return true;
    case CMD_OTA_BEGIN:
        if (len != sizeof(size)) {
            reply(OTA_ERR_SIZE);
        } else if (!can_start) {
            reply(OTA_ERR_BUSY);
        } else {
            memcpy(&size, arg, sizeof(size));
            begin(size);
        }
        return true;
    default:
        return false;
    }
}

static void roll_back(void *arg)
{
    ESP_LOGE(TAG, "not confirmed, rolling back");
    vTaskDelay(pdMS_TO_TICKS(50)); // ログを送り切る
    esp_ota_mark_app_invalid_rollback_and_reboot();
}

void ota_init(void)
{
    const esp_timer_create_args_t args = {.callback = roll_back, .name = "ota_confirm"};
    ESP_ERROR_CHECK(esp_timer_create(&args, &s_confirm_timer));
    if (pending()) {
        esp_timer_start_once(s_confirm_timer, CONFIRM_US);
    }
    send_version();
}
