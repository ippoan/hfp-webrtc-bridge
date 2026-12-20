// 携帯とのハンズフリー接続 (HFP の Hands-Free Unit 側)。
#pragma once

#include <stdbool.h>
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
    EV_HISTORY = 10,     // 履歴の 1 件。HISTORY_* の 1 バイト、携帯の MAC、続けて「日時,番号」(ASCII)
    EV_HISTORY_END = 11, // 携帯 1 台分の終わり。結果 (0 = 成功)、着信の件数、不在の件数、携帯の MAC、残りの台数
    EV_PHONES = 12,      // 登録済みの携帯の MAC を並べたもの。CMD_PHONES への返事と、増減したときに送る
    EV_PHONE_ADDED = 13, // 登録できた。携帯の MAC、続けて携帯の名前 (UTF-8)
    EV_OTA = 14,         // OTA_* の 1 バイト、書けたバイト数 (4 バイト)
    EV_VERSION = 15,     // 確定待ちなら 1、続けて版 (ASCII)。CMD_VERSION への返事と、起動時に送る
};

enum { // EV_OTA の結果
    OTA_READY = 0,
    OTA_ACK = 1,
    OTA_DONE = 2, // 検証まで済んだ。0.5 秒後に再起動する
    OTA_ERR_SIZE = 0x80,
    OTA_ERR_BUSY = 0x81, // 着信中・通話中・履歴の読み取り中
    OTA_ERR_WRITE = 0x82,
    OTA_ERR_VERIFY = 0x83,
    OTA_ERR_STATE = 0x84, // 始めていない
};

enum {
    HISTORY_RECEIVED = 1, // 出た着信
    HISTORY_MISSED = 2,
    HISTORY_NOT_NOW = 0xFE, // EV_HISTORY_END の結果。その携帯の登録が無い・通話中・前の読み取り中
};

enum { // EV_STATUS の中身
    ST_PAIRED = 0x01,    // 登録済みの携帯がある
    ST_CONNECTED = 0x02, // 携帯とつなぎっぱなしになっている
    ST_RINGING = 0x04,
    ST_IN_CALL = 0x08,
    ST_AUDIO = 0x10,
    ST_PAIRING = 0x20, // 新しい携帯の登録を受け付けている
};

enum { // FRAME_COMMAND の先頭 1 バイト
    CMD_ANSWER = 1,
    CMD_HANGUP = 2, // 着信中なら拒否
    CMD_CONNECT = 3, // 続けて携帯の MAC。つなぎっぱなしにして着信を知らせる (登録が 1 台なら MAC は省ける)
    CMD_PAIR = 4,        // 2 分間、新しい携帯の登録を受け付ける
    CMD_PAIR_CANCEL = 5,
    CMD_STATUS = 6,
    CMD_HISTORY = 7, // 着信・不在着信の履歴を読む。続けて携帯の MAC、無ければ登録済みの全部を順に
    CMD_PHONES = 8,
    CMD_REMOVE = 9, // 続けて携帯の MAC。登録を消す
    CMD_DISCONNECT = 10, // つなぎっぱなしをやめる
    CMD_VERSION = 11,
    CMD_OTA_BEGIN = 12, // 続けてファームの大きさ (4 バイト)
    CMD_OTA_CONFIRM = 13,
};

// Bluetooth のタスクから呼ばれる。中で待たないこと。
typedef void (*hfp_event_cb_t)(uint8_t event, const void *arg, size_t len);

esp_err_t hfp_start(hfp_event_cb_t on_event);
// 着信中・通話中・履歴の読み取り中
bool hfp_busy(void);
void hfp_command(uint8_t cmd, const uint8_t *arg, size_t len);

// 携帯から来た音。len バイトたまるか、timeout_ms のあいだ何も来なくなるまで待ち、読めたバイト数を返す。
size_t hfp_audio_read(void *buf, size_t len, uint32_t timeout_ms);
// 携帯へ送る音。あふれた分は捨てる。
void hfp_audio_write(const void *buf, size_t len);
