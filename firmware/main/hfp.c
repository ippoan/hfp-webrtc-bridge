#include <string.h>

#include "esp_bt.h"
#include "esp_bt_device.h"
#include "esp_bt_main.h"
#include "esp_check.h"
#include "esp_gap_bt_api.h"
#include "esp_hf_client_api.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"

#include "hfp.h"
#include "history.h"

static const char *TAG = "hfp";

#define AUDIO_BUF_BYTES (HFP_SAMPLE_RATE * 2 / 5) // 200 ms
#define FIRST_CONNECT_US (8 * 1000 * 1000)
#define RECONNECT_US (15 * 1000 * 1000)
#define PAIRING_US (120 * 1000 * 1000)
#define AUDIO_WAIT_US (1000 * 1000)
#define PRIME_BYTES (HFP_SAMPLE_RATE * 2 / 25)    // 40 ms

static hfp_event_cb_t s_on_event;
static StreamBufferHandle_t s_up;   // 携帯 -> link
static StreamBufferHandle_t s_down; // link -> 携帯
static esp_timer_handle_t s_reconnect_timer;
static esp_timer_handle_t s_pairing_timer;
static volatile bool s_pairing;
static volatile bool s_hold;  // s_peer とつなぎっぱなしにする (CMD_CONNECT)。ふだんは false で、どの携帯ともつながない
static esp_bd_addr_t s_peer;
static volatile bool s_connected; // s_peer とつながっている
static volatile int s_attempts; // 結果がまだ返っていない接続の要求の数
static bool s_ringing;
static bool s_in_call;
static volatile bool s_audio_on;
static volatile bool s_want_audio; // PC から出た通話。これ以外の音声は携帯に返す
static esp_timer_handle_t s_audio_timer;
static bool s_playing; // s_down がたまって流し始めたか

// 携帯の音が 1 個届くたびに呼ばれる。同じ長さを送り返すことで、送りの速さを携帯の時計に合わせる。
static void on_audio(esp_hf_sync_conn_hdl_t hdl, esp_hf_audio_buff_t *buf, bool is_bad_frame)
{
    if (!s_audio_on) { // 携帯に返している途中
        esp_hf_client_audio_buff_free(buf);
        return;
    }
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
    static bool expected; // つないでいるのが s_peer か
    if (event == ESP_HF_CLIENT_CONNECTION_STATE_EVT &&
        param->conn_stat.state == ESP_HF_CLIENT_CONNECTION_STATE_CONNECTED) {
        expected = s_hold && memcmp(param->conn_stat.remote_bda, s_peer, sizeof(s_peer)) == 0;
        if (!expected) { // 携帯のほうからつないできた。通話に関わらないよう切る
            ESP_LOGI(TAG, "unwanted connection, closing");
            esp_hf_client_disconnect(param->conn_stat.remote_bda);
        }
    }
    if (!expected && event != ESP_HF_CLIENT_CONNECTION_STATE_EVT && event != ESP_HF_CLIENT_AUDIO_STATE_EVT) {
        return;
    }
    switch (event) {
    case ESP_HF_CLIENT_CONNECTION_STATE_EVT:
        ESP_LOGI(TAG, "connection state %d", param->conn_stat.state);
        s_attempts = 0;
        if (param->conn_stat.state == ESP_HF_CLIENT_CONNECTION_STATE_SLC_CONNECTED && expected) {
            s_connected = true;
            s_on_event(EV_PHONE_CONNECTED, s_peer, sizeof(s_peer));
        } else if (param->conn_stat.state == ESP_HF_CLIENT_CONNECTION_STATE_DISCONNECTED) {
            s_ringing = s_in_call = s_want_audio = false;
            if (s_connected) { // つなぎ直しの失敗では知らせない
                s_connected = false;
                s_on_event(EV_PHONE_DISCONNECTED, NULL, 0);
            }
        }
        break;

    case ESP_HF_CLIENT_CIND_CALL_SETUP_EVT:
        if (param->call_setup.status == ESP_HF_CALL_SETUP_STATUS_INCOMING) {
            s_ringing = true;
            s_on_event(EV_RINGING, s_peer, sizeof(s_peer));
        } else if (s_ringing) {
            s_ringing = false;
            if (!s_in_call) { // 出ないまま鳴り止んだ
                s_want_audio = false;
                s_on_event(EV_CALL_ENDED, NULL, 0);
            }
        }
        break;

    case ESP_HF_CLIENT_CIND_CALL_EVT: {
        bool in_call = param->call.status == ESP_HF_CALL_STATUS_CALL_IN_PROGRESS;
        if (in_call != s_in_call) {
            s_in_call = in_call;
            if (!in_call) {
                s_want_audio = false;
            } else if (s_want_audio) {
                esp_timer_start_once(s_audio_timer, AUDIO_WAIT_US);
            }
            s_on_event(in_call ? EV_CALL_ACTIVE : EV_CALL_ENDED, NULL, 0);
        }
        break;
    }

    case ESP_HF_CLIENT_CLIP_EVT: // 番号は個人情報なのでログに出さない
        if (param->clip.number) {
            s_on_event(EV_CALLER_ID, param->clip.number, strlen(param->clip.number));
        }
        break;

    case ESP_HF_CLIENT_AUDIO_STATE_EVT:
        ESP_LOGI(TAG, "audio state %d, frame %u", param->audio_stat.state, param->audio_stat.preferred_frame_size);
        if (param->audio_stat.state == ESP_HF_CLIENT_AUDIO_STATE_CONNECTED && !s_want_audio) {
            ESP_LOGI(TAG, "audio back to phone");
            esp_hf_client_disconnect_audio(param->audio_stat.remote_bda);
        } else if (param->audio_stat.state == ESP_HF_CLIENT_AUDIO_STATE_CONNECTED) {
            uint8_t drop[64];
            while (xStreamBufferReceive(s_down, drop, sizeof(drop), 0)) { // 前の通話の残り
            }
            s_playing = false;
            s_audio_on = true;
            esp_hf_client_register_audio_data_callback(on_audio);
            s_on_event(EV_AUDIO_ON, NULL, 0);
        } else if (param->audio_stat.state == ESP_HF_CLIENT_AUDIO_STATE_DISCONNECTED && s_audio_on) {
            s_audio_on = false;
            s_on_event(EV_AUDIO_OFF, NULL, 0);
        }
        break;

    default:
        break;
    }
}

// PC から出たのに携帯が音声を回してこないとき (着信音の段階で返したあとなど) は、こちらから取りに行く
static void take_audio(void *arg)
{
    if (s_want_audio && s_in_call && !s_audio_on) {
        esp_hf_client_connect_audio(s_peer);
    }
}

static void send_status(void)
{
    uint8_t st[1 + sizeof(s_peer)] = {0};
    st[0] = (esp_bt_gap_get_bond_device_num() > 0 ? ST_PAIRED : 0) | (s_connected ? ST_CONNECTED : 0) |
            (s_ringing ? ST_RINGING : 0) | (s_in_call ? ST_IN_CALL : 0) | (s_audio_on ? ST_AUDIO : 0) |
            (s_pairing ? ST_PAIRING : 0);
    if (s_connected) {
        memcpy(st + 1, s_peer, sizeof(s_peer));
    }
    s_on_event(EV_STATUS, st, sizeof(st));
}

static void schedule_reconnect(uint64_t us)
{
    esp_timer_stop(s_reconnect_timer);
    esp_timer_start_once(s_reconnect_timer, us);
}

// 受付中だけ、ほかの機器から見えて新しい登録ができる。携帯が 1 台も無いあいだは受付を閉じない。
static void set_pairing(bool on)
{
    bool paired = esp_bt_gap_get_bond_device_num() > 0;
    s_pairing = on || !paired;
    esp_timer_stop(s_pairing_timer);
    if (s_pairing && paired) {
        esp_timer_start_once(s_pairing_timer, PAIRING_US);
    }
    esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, s_pairing ? ESP_BT_GENERAL_DISCOVERABLE : ESP_BT_NON_DISCOVERABLE);
    ESP_LOGI(TAG, "%s", s_pairing ? "waiting for pairing" : "paired");
    send_status();
}

static void pairing_timeout(void *arg)
{
    set_pairing(false);
}

static int bonded(esp_bd_addr_t list[CONFIG_BT_SMP_MAX_BONDS])
{
    int count = CONFIG_BT_SMP_MAX_BONDS;
    return esp_bt_gap_get_bond_device_num() > 0 && esp_bt_gap_get_bond_device_list(&count, list) == ESP_OK ? count : 0;
}

static bool is_bonded(const uint8_t *bda)
{
    esp_bd_addr_t list[CONFIG_BT_SMP_MAX_BONDS];
    for (int i = bonded(list) - 1; i >= 0; i--) {
        if (memcmp(list[i], bda, sizeof(esp_bd_addr_t)) == 0) {
            return true;
        }
    }
    return false;
}

static void send_phones(void)
{
    esp_bd_addr_t list[CONFIG_BT_SMP_MAX_BONDS];
    s_on_event(EV_PHONES, list, bonded(list) * sizeof(esp_bd_addr_t));
}

static void on_gap(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param)
{
    switch (event) {
    case ESP_BT_GAP_AUTH_CMPL_EVT:
        ESP_LOGI(TAG, "auth status %d", param->auth_cmpl.stat);
        if (s_pairing && param->auth_cmpl.stat == ESP_BT_STATUS_SUCCESS) {
            uint8_t body[sizeof(esp_bd_addr_t) + 80];
            memcpy(body, param->auth_cmpl.bda, sizeof(esp_bd_addr_t));
            size_t n = strnlen((const char *)param->auth_cmpl.device_name, 80);
            memcpy(body + sizeof(esp_bd_addr_t), param->auth_cmpl.device_name, n);
            s_on_event(EV_PHONE_ADDED, body, sizeof(esp_bd_addr_t) + n);
            send_phones();
            set_pairing(false);
        }
        break;
    case ESP_BT_GAP_REMOVE_BOND_DEV_COMPLETE_EVT:
        send_phones();
        set_pairing(s_pairing); // 1 台も無くなったら受付を開く
        break;
    case ESP_BT_GAP_CFM_REQ_EVT:
        // 画面が無いので番号の照合はできない。受付中だけ認める
        esp_bt_gap_ssp_confirm_reply(param->cfm_req.bda, s_pairing);
        break;
    default:
        break;
    }
}

// つなぎっぱなしにする携帯とつながっていなければ、15 秒ごとにつなぎに行く。
// 再起動の直後は携帯が古い接続をまだ覚えていて、すぐつなぎに行くと衝突する (status 0x0b)。
// 衝突すると IDF (v5.5.3) は接続中のまま固まり、以後の接続の要求を無視する。結果が返らなければ再起動する。
static void reconnect(void *arg)
{
    esp_timer_start_once(s_reconnect_timer, RECONNECT_US);
    if (!s_hold || s_connected || s_pairing) {
        s_attempts = 0;
        return;
    }
    if (s_attempts >= 2) {
        ESP_LOGE(TAG, "connect stuck, restarting");
        vTaskDelay(pdMS_TO_TICKS(50)); // ログを送り切る
        esp_restart();
    }
    s_attempts++;
    esp_hf_client_connect(s_peer);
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
    ESP_RETURN_ON_ERROR(history_init(on_event), TAG, "history init");

    const esp_timer_create_args_t audio_args = {.callback = take_audio, .name = "hfp_audio"};
    ESP_RETURN_ON_ERROR(esp_timer_create(&audio_args, &s_audio_timer), TAG, "audio timer");
    const esp_timer_create_args_t pairing_args = {.callback = pairing_timeout, .name = "hfp_pairing"};
    ESP_RETURN_ON_ERROR(esp_timer_create(&pairing_args, &s_pairing_timer), TAG, "pairing timer");
    const esp_timer_create_args_t timer_args = {.callback = reconnect, .name = "hfp_reconnect"};
    ESP_RETURN_ON_ERROR(esp_timer_create(&timer_args, &s_reconnect_timer), TAG, "reconnect timer");
    set_pairing(false);
    send_phones();
    return ESP_OK;
}

bool hfp_busy(void)
{
    return s_ringing || s_in_call || history_busy();
}

static void stop_hold(void)
{
    s_hold = false;
    esp_timer_stop(s_reconnect_timer);
    if (s_connected) {
        esp_hf_client_disconnect(s_peer);
    }
}

static void start_hold(const uint8_t *bda)
{
    if (s_hold && s_connected && memcmp(s_peer, bda, sizeof(s_peer)) == 0) {
        return;
    }
    bool switching = s_connected;
    stop_hold();
    memcpy(s_peer, bda, sizeof(s_peer));
    s_attempts = 0;
    s_hold = true;
    // 起動の直後は衝突を避けて待つ (reconnect の説明)
    int64_t wait = FIRST_CONNECT_US - esp_timer_get_time();
    int64_t least = switching ? 2 * 1000 * 1000 : 1000;
    schedule_reconnect(wait > least ? wait : least);
}

static void read_history(const uint8_t *bda)
{
    esp_bd_addr_t list[CONFIG_BT_SMP_MAX_BONDS];
    int count = 0;
    if (!s_ringing && !s_in_call && !s_pairing) {
        if (!bda) {
            count = bonded(list);
        } else if (is_bonded(bda)) {
            memcpy(list[count++], bda, sizeof(esp_bd_addr_t));
        }
    }
    history_request(list, count);
}

void hfp_command(uint8_t cmd, const uint8_t *arg, size_t len)
{
    const uint8_t *bda = len == sizeof(esp_bd_addr_t) ? arg : NULL;
    esp_bd_addr_t list[CONFIG_BT_SMP_MAX_BONDS];
    if (len && !bda) {
        ESP_LOGW(TAG, "bad argument for command %u", cmd);
        return;
    }
    switch (cmd) {
    case CMD_ANSWER:
        if (s_ringing) {
            s_want_audio = true;
            esp_hf_client_answer_call();
        }
        break;
    case CMD_HANGUP:
        if (s_ringing || s_in_call) {
            esp_hf_client_reject_call(); // AT+CHUP。着信中は拒否、通話中は切断
        }
        break;
    case CMD_CONNECT:
        if (!bda && bonded(list) == 1) {
            bda = list[0];
        }
        if (bda && is_bonded(bda)) {
            start_hold(bda);
        }
        break;
    case CMD_DISCONNECT:
        stop_hold();
        break;
    case CMD_PAIR:
        if (!s_ringing && !s_in_call && bonded(list) < CONFIG_BT_SMP_MAX_BONDS) {
            set_pairing(true);
        }
        break;
    case CMD_PAIR_CANCEL:
        if (s_pairing) {
            set_pairing(false);
        }
        break;
    case CMD_STATUS:
        send_status();
        break;
    case CMD_HISTORY:
        read_history(bda);
        break;
    case CMD_PHONES:
        send_phones();
        break;
    case CMD_REMOVE:
        if (bda && is_bonded(bda)) {
            if (s_hold && memcmp(s_peer, bda, sizeof(s_peer)) == 0) {
                stop_hold();
            }
            esp_bd_addr_t target;
            memcpy(target, bda, sizeof(target));
            esp_bt_gap_remove_bond_device(target);
        } else {
            send_phones();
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
