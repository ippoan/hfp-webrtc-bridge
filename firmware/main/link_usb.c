// (b) USB シリアル。無印 ESP32 はネイティブ USB を持たないので、基板の USB シリアル変換チップにつながる UART0 を使う。
#include <stdatomic.h>
#include <stdio.h>

#include "driver/uart.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "link.h"

static const char *TAG = "link_usb";

#define PORT UART_NUM_0

static frame_cb_t s_on_frame;
static atomic_uint_fast8_t s_seq;

void link_send(uint8_t type, const void *payload, size_t len)
{
    uint8_t out[FRAME_MAX_LEN];
    size_t n = frame_encode(out, type, atomic_fetch_add(&s_seq, 1), payload, len);
    size_t room = 0;
    if (n && uart_get_tx_buffer_free_size(PORT, &room) == ESP_OK && room >= n) {
        uart_write_bytes(PORT, out, n);
    }
}

// ログも同じ線に出るので、フレームに包んで混ざらないようにする
static int log_vprintf(const char *fmt, va_list ap)
{
    char line[160];
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    if (n > 0) {
        link_send(FRAME_LOG, line, n < (int)sizeof(line) ? n : sizeof(line) - 1);
    }
    return n;
}

static void rx_task(void *arg)
{
    static frame_parser_t parser;
    static uint8_t buf[256];
    for (;;) {
        int n = uart_read_bytes(PORT, buf, sizeof(buf), pdMS_TO_TICKS(10));
        if (n > 0) {
            frame_feed(&parser, buf, n, s_on_frame);
        }
    }
}

esp_err_t link_start(frame_cb_t on_frame)
{
    s_on_frame = on_frame;
    const uart_config_t cfg = {
        .baud_rate = CONFIG_BRIDGE_USB_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_RETURN_ON_ERROR(uart_driver_install(PORT, 2048, 4096, 0, NULL, 0), TAG, "uart install");
    ESP_RETURN_ON_ERROR(uart_param_config(PORT, &cfg), TAG, "uart config");
    esp_log_set_vprintf(log_vprintf);
    return xTaskCreate(rx_task, "link_rx", 4096, NULL, 10, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
