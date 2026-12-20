// 携帯とのハンズフリー接続 (HFP の Hands-Free Unit 側)。
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define HFP_SAMPLE_RATE 8000 // CVSD。s16le モノラル

enum { // FRAME_EVENT の先頭 1 バイト
    EV_PHONE_CONNECTED = 1, // 続けて携帯の MAC (6 バイト)
    EV_PHONE_DISCONNECTED = 2,
    EV_RINGING = 3,         // 続けて携帯の MAC (6 バイト)
    EV_CALLER_ID = 4, // 続けて電話番号 (ASCII)
    EV_CALL_ACTIVE = 5,
    EV_CALL_ENDED = 6, // 不在着信・拒否も含む
    EV_AUDIO_ON = 7,
    EV_AUDIO_OFF = 8,
    EV_STATUS = 9, // 続けて ST_* を合わせた 1 バイトと、携帯の MAC (6 バイト)。CMD_STATUS への返事と、登録の受付の開始・終了で送る
    EV_HISTORY = 10,     // 履歴の 1 件。HISTORY_* の 1 バイト、続けて「日時,番号」(ASCII)
    EV_HISTORY_END = 11, // 続けて結果 (0 = 成功)、着信の件数、不在の件数
};

enum {
    HISTORY_RECEIVED = 1, // 出た着信
    HISTORY_MISSED = 2,
    HISTORY_NOT_NOW = 0xFE, // EV_HISTORY_END の結果。携帯が無い・通話中・前の読み取り中
};

enum { // EV_STATUS の中身
    ST_PAIRED = 0x01,    // 登録済みの携帯がある
    ST_CONNECTED = 0x02, // 携帯とつながっている
    ST_RINGING = 0x04,
    ST_IN_CALL = 0x08,
    ST_AUDIO = 0x10,
    ST_PAIRING = 0x20, // 新しい携帯の登録を受け付けている
};

enum { // FRAME_COMMAND の先頭 1 バイト
    CMD_ANSWER = 1,
    CMD_HANGUP = 2, // 着信中なら拒否
    CMD_RECONNECT = 3,
    CMD_PAIR = 4,        // 2 分間、新しい携帯の登録を受け付ける
    CMD_PAIR_CANCEL = 5,
    CMD_STATUS = 6,
    CMD_HISTORY = 7, // 携帯の着信・不在着信の履歴を読む
};

// Bluetooth のタスクから呼ばれる。中で待たないこと。
typedef void (*hfp_event_cb_t)(uint8_t event, const void *arg, size_t len);

esp_err_t hfp_start(hfp_event_cb_t on_event);
void hfp_command(uint8_t cmd);

// 携帯から来た音。len バイトたまるか、timeout_ms のあいだ何も来なくなるまで待ち、読めたバイト数を返す。
size_t hfp_audio_read(void *buf, size_t len, uint32_t timeout_ms);
// 携帯へ送る音。あふれた分は捨てる。
void hfp_audio_write(const void *buf, size_t len);
