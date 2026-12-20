#include <string.h>

#include "esp_bt.h"
#include "esp_bt_device.h"
#include "esp_bt_main.h"
#include "esp_check.h"
#include "esp_gap_bt_api.h"
#include "esp_hf_client_api.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"

#include "hfp.h"

static const char *TAG = "hfp";

#define AUDIO_BUF_BYTES (HFP_SAMPLE_RATE * 2 / 5) // 200 ms
#define PRIME_BYTES (HFP_SAMPLE_RATE * 2 / 25)    // 40 ms

static hfp_event_cb_t s_on_event;
static StreamBufferHandle_t s_up;   // 携帯 -> link
static StreamBufferHandle_t s_down; // link -> 携帯
static bool s_ringing;
static bool s_in_call;
static volatile bool s_audio_on;
static bool s_playing; // s_down がたまって流し始めたか

// 携帯の音が 1 個届くたびに呼ばれる。同じ長さを送り返すことで、送りの速さを携帯の時計に合わせる。
static void on_audio(esp_hf_sync_conn_hdl_t hdl, esp_hf_audio_buff_t *buf, bool is_bad_frame)
{
    if (is_bad_frame) {
        memset(buf->data, 0, buf->data_len); // 時間をずらさないよう無音で埋める
    }
    xStreamBufferSend(s_up, buf->data, buf->data_len, 0);

    // 40 ms たまってから流し始める。足りなくなったら無音にして、またためる
    size_t ready = xStreamBufferBytesAvailable(s_down);
    s_playing = ready >= (s_playing ? buf->data_len : PRIME_BYTES);
    if (s_playing) {
        xStreamBufferReceive(s_down, buf->data, buf->data_len, 0);
    } else {
        memset(buf->data, 0, buf->data_len);
    }
    if (esp_hf_client_audio_data_send(hdl, buf) != ESP_OK) {
        esp_hf_client_audio_buff_free(buf);
    }
}

static void on_hf(esp_hf_client_cb_event_t event, esp_hf_client_cb_param_t *param)
{
    switch (event) {
    case ESP_HF_CLIENT_CONNECTION_STATE_EVT:
        ESP_LOGI(TAG, "connection state %d", param->conn_stat.state);
        if (param->conn_stat.state == ESP_HF_CLIENT_CONNECTION_STATE_SLC_CONNECTED) {
            s_on_event(EV_PHONE_CONNECTED, NULL);
        } else if (param->conn_stat.state == ESP_HF_CLIENT_CONNECTION_STATE_DISCONNECTED) {
            s_ringing = s_in_call = false;
            s_on_event(EV_PHONE_DISCONNECTED, NULL);
            // TODO: 圏外に出て切れたときのつなぎ直し (今は携帯側の自動接続に任せる)
        }
        break;

    case ESP_HF_CLIENT_CIND_CALL_SETUP_EVT:
        if (param->call_setup.status == ESP_HF_CALL_SETUP_STATUS_INCOMING) {
            s_ringing = true;
            s_on_event(EV_RINGING, NULL);
        } else if (s_ringing) {
            s_ringing = false;
            if (!s_in_call) { // 出ないまま鳴り止んだ
                s_on_event(EV_CALL_ENDED, NULL);
            }
        }
        break;

    case ESP_HF_CLIENT_CIND_CALL_EVT: {
        bool in_call = param->call.status == ESP_HF_CALL_STATUS_CALL_IN_PROGRESS;
        if (in_call != s_in_call) {
            s_in_call = in_call;
            s_on_event(in_call ? EV_CALL_ACTIVE : EV_CALL_ENDED, NULL);
        }
        break;
    }

    case ESP_HF_CLIENT_CLIP_EVT: // 番号は個人情報なのでログに出さない
        if (param->clip.number) {
            s_on_event(EV_CALLER_ID, param->clip.number);
        }
        break;

    case ESP_HF_CLIENT_AUDIO_STATE_EVT:
        ESP_LOGI(TAG, "audio state %d, frame %u", param->audio_stat.state, param->audio_stat.preferred_frame_size);
        if (param->audio_stat.state == ESP_HF_CLIENT_AUDIO_STATE_CONNECTED) {
            uint8_t drop[64];
            while (xStreamBufferReceive(s_down, drop, sizeof(drop), 0)) { // 前の通話の残り
            }
            s_playing = false;
            s_audio_on = true;
            esp_hf_client_register_audio_data_callback(on_audio);
            s_on_event(EV_AUDIO_ON, NULL);
        } else if (param->audio_stat.state == ESP_HF_CLIENT_AUDIO_STATE_DISCONNECTED) {
            s_audio_on = false;
            s_on_event(EV_AUDIO_OFF, NULL);
        }
        break;

    default:
        break;
    }
}

// 登録済みの携帯が無いときだけ、ほかの機器から見える状態にする。
// 登録をやり直すには flash を消す (TODO: ボタンの長押しなど。機種が決まってから)。
static void update_scan_mode(void)
{
    bool paired = esp_bt_gap_get_bond_device_num() > 0;
    esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, paired ? ESP_BT_NON_DISCOVERABLE : ESP_BT_GENERAL_DISCOVERABLE);
    ESP_LOGI(TAG, "%s", paired ? "paired" : "waiting for pairing");
}

static void on_gap(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param)
{
    switch (event) {
    case ESP_BT_GAP_AUTH_CMPL_EVT:
        ESP_LOGI(TAG, "auth status %d", param->auth_cmpl.stat);
        update_scan_mode();
        break;
    case ESP_BT_GAP_CFM_REQ_EVT:
        // 画面が無いので番号の照合はできない。登録済みの携帯があるときは新しい登録を断る
        esp_bt_gap_ssp_confirm_reply(param->cfm_req.bda, esp_bt_gap_get_bond_device_num() == 0);
        break;
    default:
        break;
    }
}

esp_err_t hfp_start(hfp_event_cb_t on_event)
{
    s_on_event = on_event;
    s_up = xStreamBufferCreate(AUDIO_BUF_BYTES, 1);
    s_down = xStreamBufferCreate(AUDIO_BUF_BYTES, 1);
    ESP_RETURN_ON_FALSE(s_up && s_down, ESP_ERR_NO_MEM, TAG, "audio buffer");

    ESP_RETURN_ON_ERROR(esp_bt_controller_mem_release(ESP_BT_MODE_BLE), TAG, "release ble");
    esp_bt_controller_config_t ctrl = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_bt_controller_init(&ctrl), TAG, "controller init");
    ESP_RETURN_ON_ERROR(esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT), TAG, "controller enable");
    esp_bluedroid_config_t bluedroid = BT_BLUEDROID_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_bluedroid_init_with_cfg(&bluedroid), TAG, "bluedroid init");
    ESP_RETURN_ON_ERROR(esp_bluedroid_enable(), TAG, "bluedroid enable");

    ESP_RETURN_ON_ERROR(esp_bt_gap_register_callback(on_gap), TAG, "gap callback");
    ESP_RETURN_ON_ERROR(esp_bt_gap_set_device_name(CONFIG_BRIDGE_DEVICE_NAME), TAG, "device name");
    esp_bt_io_cap_t iocap = ESP_BT_IO_CAP_NONE;
    ESP_RETURN_ON_ERROR(esp_bt_gap_set_security_param(ESP_BT_SP_IOCAP_MODE, &iocap, sizeof(uint8_t)), TAG, "iocap");
    ESP_RETURN_ON_ERROR(esp_hf_client_register_callback(on_hf), TAG, "hf callback");
    ESP_RETURN_ON_ERROR(esp_hf_client_init(), TAG, "hf init");

    update_scan_mode();

    esp_bd_addr_t peer;
    int count = 1;
    if (esp_bt_gap_get_bond_device_num() > 0 && esp_bt_gap_get_bond_device_list(&count, &peer) == ESP_OK) {
        esp_hf_client_connect(peer);
    }
    return ESP_OK;
}

void hfp_command(uint8_t cmd)
{
    switch (cmd) {
    case CMD_ANSWER:
        if (s_ringing) {
            esp_hf_client_answer_call();
        }
        break;
    case CMD_HANGUP:
        if (s_ringing || s_in_call) {
            esp_hf_client_reject_call(); // AT+CHUP。着信中は拒否、通話中は切断
        }
        break;
    default:
        ESP_LOGW(TAG, "unknown command %u", cmd);
    }
}

size_t hfp_audio_read(void *buf, size_t len, uint32_t timeout_ms)
{
    // StreamBuffer は 1 バイトでもあればすぐ返すので、len たまるまで繰り返す
    size_t got = 0;
    while (got < len) {
        size_t n = xStreamBufferReceive(s_up, (uint8_t *)buf + got, len - got, pdMS_TO_TICKS(timeout_ms));
        if (n == 0) {
            break;
        }
        got += n;
    }
    return got;
}

void hfp_audio_write(const void *buf, size_t len)
{
    // s16 の途中で切れると以後ずっと雑音になるので、丸ごと入るときだけ入れる
    if (s_audio_on && len % 2 == 0 && xStreamBufferSpacesAvailable(s_down) >= len) {
        xStreamBufferSend(s_down, buf, len, 0);
    }
}
