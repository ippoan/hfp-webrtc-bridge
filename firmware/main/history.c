#include "history.h"

#include <string.h>

#include "esp_check.h"
#include "esp_log.h"
#include "esp_pbac_api.h"
#include "esp_timer.h"

#include "vcard.h"

static const char *TAG = "history";

#define MAX_CALLS 50 // 種類ごと。新しい順に届く
#define TIMEOUT_US (40 * 1000 * 1000) // 1 台あたり。携帯で許可を押すのを待つ時間を含む

static const struct {
    uint8_t kind;
    const char *path;
} s_books[] = {
    {HISTORY_RECEIVED, "telecom/ich.vcf"},
    {HISTORY_MISSED, "telecom/mch.vcf"},
};
#define BOOKS (sizeof(s_books) / sizeof(s_books[0]))

static hfp_event_cb_t s_on_event;
static volatile bool s_busy;
static esp_bd_addr_t s_phones[CONFIG_BT_SMP_MAX_BONDS];
static int s_phone, s_phone_count; // 今読んでいる s_phones の番号と台数
static esp_pbac_conn_hdl_t s_handle;
static esp_timer_handle_t s_timer;
static size_t s_book;            // 今読んでいる s_books の番号
static uint8_t s_status;
static uint8_t s_count[BOOKS];
static vcard_parser_t s_parser;

// payload は 種類、MAC、`日時,番号,名前`。名前が無くても最後のカンマは付ける
static void on_call(const char *time, const char *number, const char *name)
{
    char body[1 + sizeof(esp_bd_addr_t) + sizeof(s_parser.time) + sizeof(s_parser.number) + sizeof(s_parser.fn)];
    body[0] = s_books[s_book].kind;
    memcpy(body + 1, s_phones[s_phone], sizeof(esp_bd_addr_t));
    size_t n = 1 + sizeof(esp_bd_addr_t);
    n += strlcpy(body + n, time, sizeof(body) - n);
    body[n++] = ',';
    n += strlcpy(body + n, number, sizeof(body) - n);
    body[n++] = ',';
    n += strlcpy(body + n, name, sizeof(body) - n);
    s_on_event(EV_HISTORY, body, n);
    s_count[s_book]++;
}

static void send_end(uint8_t status, const uint8_t *phone, uint8_t left)
{
    uint8_t body[1 + BOOKS + sizeof(esp_bd_addr_t) + 1] = {status};
    memcpy(body + 1, s_count, BOOKS);
    if (phone) {
        memcpy(body + 1 + BOOKS, phone, sizeof(esp_bd_addr_t));
    }
    body[sizeof(body) - 1] = left;
    s_on_event(EV_HISTORY_END, body, sizeof(body));
}

static void finish(uint8_t status);

static void start(void)
{
    s_book = 0;
    s_status = ESP_PBAC_SUCCESS;
    s_handle = 0;
    memset(s_count, 0, sizeof(s_count));
    esp_timer_start_once(s_timer, TIMEOUT_US);
    if (esp_pbac_connect(s_phones[s_phone]) != ESP_OK) {
        finish(ESP_PBAC_FAILURE);
    }
}

// 1 台分を終えて、次の携帯へ
static void finish(uint8_t status)
{
    esp_timer_stop(s_timer);
    ESP_LOGI(TAG, "done, status 0x%02x", status); // 番号・名前・件数は出さない
    const uint8_t *phone = s_phones[s_phone];
    int left = s_phone_count - s_phone - 1;
    if (left == 0) {
        s_busy = false;
    }
    send_end(status, phone, left);
    if (left > 0) {
        s_phone++;
        start();
    }
}

static void on_timeout(void *arg)
{
    if (s_busy) {
        if (s_handle) {
            s_status = ESP_PBAC_FAILURE;
            esp_pbac_disconnect(s_handle);
        }
        finish(ESP_PBAC_FAILURE);
    }
}

static void pull(esp_pbac_conn_hdl_t handle)
{
    memset(&s_parser, 0, sizeof(s_parser));
    esp_pbac_pull_phone_book_app_param_t param = {
        .include_property_selector = 1,
        .include_format = 1,
        .include_max_list_count = 1,
        .format = 1, // vCard 3.0。2.1 しか返さない携帯もあり、vcard.h は両方読む
        // VERSION・FN・N (規格で必須)、TEL、通話の日時。名前 (連絡先の名前) は FN、無ければ N
        .property_selector = 1 << 0 | 1 << 1 | 1 << 2 | 1 << 7 | 1 << 28,
        .max_list_count = MAX_CALLS,
    };
    if (esp_pbac_pull_phone_book(handle, s_books[s_book].path, &param) != ESP_OK) {
        s_status = ESP_PBAC_FAILURE;
        esp_pbac_disconnect(handle);
    }
}

static void on_pbac(esp_pbac_event_t event, esp_pbac_param_t *param)
{
    if (event == ESP_PBAC_CONNECTION_STATE_EVT) {
        ESP_LOGI(TAG, "connected %d, reason 0x%02x", param->conn_stat.connected, param->conn_stat.reason);
        bool current = s_busy && memcmp(param->conn_stat.remote_bda, s_phones[s_phone], sizeof(esp_bd_addr_t)) == 0;
        if (!current) { // 時間切れにしたあとで返事が来た
            if (param->conn_stat.connected) {
                esp_pbac_disconnect(param->conn_stat.handle);
            }
        } else if (param->conn_stat.connected) {
            s_handle = param->conn_stat.handle;
            pull(s_handle);
        } else {
            // 全部読み終えて自分で切ったときだけ成功
            bool complete = s_book == BOOKS && s_status == ESP_PBAC_SUCCESS;
            uint8_t reason = param->conn_stat.reason ? param->conn_stat.reason : ESP_PBAC_FAILURE;
            finish(complete ? ESP_PBAC_SUCCESS : s_status ? s_status : reason);
        }
    } else if (event == ESP_PBAC_PULL_PHONE_BOOK_RESPONSE_EVT) {
        const struct pbac_pull_phone_book_rsp_param *rsp = &param->pull_phone_book_rsp;
        if (!s_busy || rsp->handle != s_handle || s_book >= BOOKS) {
            return;
        }
        if (rsp->result == ESP_PBAC_SUCCESS && rsp->data_len) {
            vcard_feed(&s_parser, (const char *)rsp->data, rsp->data_len, on_call);
        }
        if (rsp->final) {
            s_status = rsp->result;
            if (rsp->result == ESP_PBAC_SUCCESS && ++s_book < BOOKS) {
                pull(rsp->handle);
            } else {
                esp_pbac_disconnect(rsp->handle);
            }
        }
    }
}

esp_err_t history_init(hfp_event_cb_t on_event)
{
    s_on_event = on_event;
    const esp_timer_create_args_t args = {.callback = on_timeout, .name = "history"};
    ESP_RETURN_ON_ERROR(esp_timer_create(&args, &s_timer), TAG, "timer");
    ESP_RETURN_ON_ERROR(esp_pbac_register_callback(on_pbac), TAG, "callback");
    return esp_pbac_init();
}

bool history_busy(void)
{
    return s_busy;
}

void history_request(const esp_bd_addr_t *list, int count)
{
    if (s_busy || count <= 0) {
        const uint8_t body[1 + BOOKS + sizeof(esp_bd_addr_t) + 1] = {HISTORY_NOT_NOW};
        s_on_event(EV_HISTORY_END, body, sizeof(body));
        return;
    }
    s_busy = true;
    s_phone = 0;
    s_phone_count = count;
    memcpy(s_phones, list, count * sizeof(esp_bd_addr_t));
    start();
}
