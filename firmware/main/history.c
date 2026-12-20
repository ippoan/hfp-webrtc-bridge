#include "history.h"

#include <string.h>

#include "esp_check.h"
#include "esp_log.h"
#include "esp_pbac_api.h"

#include "vcard.h"

static const char *TAG = "history";

#define MAX_CALLS 50 // 種類ごと。新しい順に届く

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
static size_t s_book;            // 今読んでいる s_books の番号
static uint8_t s_status;
static uint8_t s_count[BOOKS];
static vcard_parser_t s_parser;

static void on_call(const char *time, const char *number)
{
    char body[1 + sizeof(s_parser.time) + sizeof(s_parser.number)];
    body[0] = s_books[s_book].kind;
    size_t n = 1;
    n += strlcpy(body + n, time, sizeof(body) - n);
    body[n++] = ',';
    n += strlcpy(body + n, number, sizeof(body) - n);
    s_on_event(EV_HISTORY, body, n);
    s_count[s_book]++;
}

static void finish(uint8_t status)
{
    uint8_t body[1 + BOOKS] = {status};
    memcpy(body + 1, s_count, BOOKS);
    ESP_LOGI(TAG, "done, status 0x%02x", status); // 番号と件数は出さない
    s_busy = false;
    s_on_event(EV_HISTORY_END, body, sizeof(body));
}

static void pull(esp_pbac_conn_hdl_t handle)
{
    memset(&s_parser, 0, sizeof(s_parser));
    esp_pbac_pull_phone_book_app_param_t param = {
        .include_property_selector = 1,
        .include_max_list_count = 1,
        // VERSION・FN・N (規格で必須)、TEL、通話の日時。名前は届いても vcard.h が読み捨てる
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
        if (param->conn_stat.connected) {
            pull(param->conn_stat.handle);
        } else if (s_busy) {
            // 全部読み終えて自分で切ったときだけ成功
            bool complete = s_book == BOOKS && s_status == ESP_PBAC_SUCCESS;
            uint8_t reason = param->conn_stat.reason ? param->conn_stat.reason : ESP_PBAC_FAILURE;
            finish(complete ? ESP_PBAC_SUCCESS : s_status ? s_status : reason);
        }
    } else if (event == ESP_PBAC_PULL_PHONE_BOOK_RESPONSE_EVT) {
        const struct pbac_pull_phone_book_rsp_param *rsp = &param->pull_phone_book_rsp;
        if (s_book >= BOOKS) {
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
    ESP_RETURN_ON_ERROR(esp_pbac_register_callback(on_pbac), TAG, "callback");
    return esp_pbac_init();
}

void history_request(const uint8_t *peer)
{
    if (!peer || s_busy) {
        const uint8_t body[1 + BOOKS] = {HISTORY_NOT_NOW};
        s_on_event(EV_HISTORY_END, body, sizeof(body));
        return;
    }
    s_busy = true;
    s_book = 0;
    s_status = ESP_PBAC_SUCCESS;
    memset(s_count, 0, sizeof(s_count));
    esp_bd_addr_t bda;
    memcpy(bda, peer, sizeof(bda));
    if (esp_pbac_connect(bda) != ESP_OK) {
        finish(ESP_PBAC_FAILURE);
    }
}
