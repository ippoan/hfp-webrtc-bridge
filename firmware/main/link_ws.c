// (a) Wi-Fi の WebSocket。1 メッセージ = 1 フレーム (binary)。
// TODO: 端末の認証 (鍵の持たせ方) が未定。決まるまで公開のサーバーにつながない。
#include "esp_check.h"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_websocket_client.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"

#include "link.h"

static const char *TAG = "link_ws";

static frame_cb_t s_on_frame;
static frame_parser_t s_parser;
static esp_websocket_client_handle_t s_ws;
static uint8_t s_seq; // link_send は main のタスクからだけ呼ばれる

void link_send(uint8_t type, const void *payload, size_t len)
{
    uint8_t out[FRAME_MAX_LEN];
    size_t n = frame_encode(out, type, s_seq++, payload, len);
    if (n && esp_websocket_client_is_connected(s_ws)) {
        esp_websocket_client_send_bin(s_ws, (const char *)out, n, pdMS_TO_TICKS(100));
    }
}

static void on_ws(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    const esp_websocket_event_data_t *ev = data;
    switch (id) {
    case WEBSOCKET_EVENT_CONNECTED:
        s_parser.n = 0;
        ESP_LOGI(TAG, "connected");
        break;
    case WEBSOCKET_EVENT_DISCONNECTED:
        ESP_LOGW(TAG, "disconnected");
        break;
    case WEBSOCKET_EVENT_DATA:
        if (ev->op_code == 0x2 || ev->op_code == 0x0) { // binary とその続き
            frame_feed(&s_parser, (const uint8_t *)ev->data_ptr, ev->data_len, s_on_frame);
        }
        break;
    }
}

static void on_net(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && (id == WIFI_EVENT_STA_START || id == WIFI_EVENT_STA_DISCONNECTED)) {
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        esp_websocket_client_start(s_ws); // 2 回目以降は起動済みで失敗するだけ (再接続は client 側がする)
    }
}

esp_err_t link_start(frame_cb_t on_frame)
{
    s_on_frame = on_frame;

    const esp_websocket_client_config_t ws_cfg = {
        .uri = CONFIG_BRIDGE_WS_URI,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .reconnect_timeout_ms = 3000,
        .network_timeout_ms = 5000,
    };
    s_ws = esp_websocket_client_init(&ws_cfg);
    ESP_RETURN_ON_FALSE(s_ws, ESP_FAIL, TAG, "ws init");
    ESP_RETURN_ON_ERROR(esp_websocket_register_events(s_ws, WEBSOCKET_EVENT_ANY, on_ws, NULL), TAG, "ws events");

    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "event loop");
    esp_netif_create_default_wifi_sta();
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_net, NULL), TAG, "wifi events");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_net, NULL), TAG, "ip events");

    const wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init), TAG, "wifi init");
    wifi_config_t wifi = {
        .sta = {.ssid = CONFIG_BRIDGE_WIFI_SSID, .password = CONFIG_BRIDGE_WIFI_PASSWORD},
    };
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "wifi mode");
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &wifi), TAG, "wifi config");
    // 省電力 (既定の MIN_MODEM) は切らない。Bluetooth と 1 本の電波を分け合うので、切ると起動に失敗する
    return esp_wifi_start();
}
