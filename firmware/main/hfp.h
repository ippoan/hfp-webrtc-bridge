// 携帯とのハンズフリー接続 (HFP の Hands-Free Unit 側)。
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define HFP_SAMPLE_RATE 8000 // CVSD。s16le モノラル

enum { // FRAME_EVENT の先頭 1 バイト
    EV_PHONE_CONNECTED = 1,
    EV_PHONE_DISCONNECTED = 2,
    EV_RINGING = 3,
    EV_CALLER_ID = 4, // 続けて電話番号 (ASCII)
    EV_CALL_ACTIVE = 5,
    EV_CALL_ENDED = 6, // 不在着信・拒否も含む
    EV_AUDIO_ON = 7,
    EV_AUDIO_OFF = 8,
};

enum { // FRAME_COMMAND の先頭 1 バイト
    CMD_ANSWER = 1,
    CMD_HANGUP = 2, // 着信中なら拒否
};

// Bluetooth のタスクから呼ばれる。中で待たないこと。
typedef void (*hfp_event_cb_t)(uint8_t event, const char *arg);

esp_err_t hfp_start(hfp_event_cb_t on_event);
void hfp_command(uint8_t cmd);

// 携帯から来た音。len バイトたまるか、timeout_ms のあいだ何も来なくなるまで待ち、読めたバイト数を返す。
size_t hfp_audio_read(void *buf, size_t len, uint32_t timeout_ms);
// 携帯へ送る音。あふれた分は捨てる。
void hfp_audio_write(const void *buf, size_t len);
