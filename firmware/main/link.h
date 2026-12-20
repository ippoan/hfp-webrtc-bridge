// 音声とイベントの送り先。link_usb.c か link_ws.c のどちらか 1 つを menuconfig で選ぶ。
#pragma once

#include "esp_err.h"
#include "frame.h"

// on_frame は link の受信タスクから呼ばれる。
esp_err_t link_start(frame_cb_t on_frame);

// 1 フレーム送る。送れないときは捨てる (音声なので待たない)。
void link_send(uint8_t type, const void *payload, size_t len);
