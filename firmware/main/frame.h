// ESP32 とPC の間のフレーム。仕様は docs/PROTOCOL.md。
// ESP-IDF に依存しない (test/frame_test.c が PC で通す)。
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define FRAME_MAGIC0 0x48 // 'H'
#define FRAME_MAGIC1 0x42 // 'B'
#define FRAME_MAX_PAYLOAD 512
#define FRAME_OVERHEAD 8 // 先頭 6 + CRC 2
#define FRAME_MAX_LEN (FRAME_MAX_PAYLOAD + FRAME_OVERHEAD)

enum {
    FRAME_AUDIO_UP = 0x01,   // 携帯 -> PC (相手の声)
    FRAME_EVENT = 0x02,      // 先頭 1 バイトが EV_*
    FRAME_LOG = 0x03,        // ログの 1 行
    FRAME_AUDIO_DOWN = 0x81, // PC -> 携帯 (こちらの声)
    FRAME_COMMAND = 0x82,    // 先頭 1 バイトが CMD_*
    FRAME_OTA_DATA = 0x83,   // 位置 (4 バイト)、続けてファームの中身
};

static inline uint16_t frame_crc16(const uint8_t *p, size_t n) // CRC-16/CCITT-FALSE
{
    uint16_t crc = 0xFFFF;
    while (n--) {
        crc ^= (uint16_t)(*p++ << 8);
        for (int i = 0; i < 8; i++) {
            crc = (uint16_t)((crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1);
        }
    }
    return crc;
}

// out は FRAME_MAX_LEN 以上。戻り値は全長、長すぎる payload は 0。
static inline size_t frame_encode(uint8_t *out, uint8_t type, uint8_t seq, const void *payload, size_t len)
{
    if (len > FRAME_MAX_PAYLOAD) {
        return 0;
    }
    out[0] = FRAME_MAGIC0;
    out[1] = FRAME_MAGIC1;
    out[2] = type;
    out[3] = seq;
    out[4] = (uint8_t)len;
    out[5] = (uint8_t)(len >> 8);
    if (len) {
        memcpy(out + 6, payload, len);
    }
    uint16_t crc = frame_crc16(out + 2, 4 + len);
    out[6 + len] = (uint8_t)crc;
    out[7 + len] = (uint8_t)(crc >> 8);
    return len + FRAME_OVERHEAD;
}

typedef struct {
    uint8_t buf[FRAME_MAX_LEN];
    size_t n;
} frame_parser_t;

typedef void (*frame_cb_t)(uint8_t type, const uint8_t *payload, size_t len);

// 受けたバイトをそのまま渡す。途中に混じったごみ (起動時の ROM の出力など) は読み飛ばす。
static inline void frame_feed(frame_parser_t *p, const uint8_t *data, size_t len, frame_cb_t cb)
{
    while (len--) {
        p->buf[p->n++] = *data++;
        for (;;) {
            size_t need = 0;
            bool bad = (p->n >= 1 && p->buf[0] != FRAME_MAGIC0) || (p->n >= 2 && p->buf[1] != FRAME_MAGIC1);
            if (!bad && p->n >= 6) {
                size_t plen = p->buf[4] | (size_t)p->buf[5] << 8;
                need = plen + FRAME_OVERHEAD;
                bad = plen > FRAME_MAX_PAYLOAD;
                if (!bad && p->n >= need) {
                    uint16_t crc = (uint16_t)(p->buf[6 + plen] | p->buf[7 + plen] << 8);
                    bad = crc != frame_crc16(p->buf + 2, 4 + plen);
                    if (!bad) {
                        cb(p->buf[2], p->buf + 6, plen);
                        p->n -= need;
                        memmove(p->buf, p->buf + need, p->n);
                    }
                }
            }
            if (!bad) {
                break;
            }
            // 1 バイト捨てて、残りから次の先頭を探し直す
            memmove(p->buf, p->buf + 1, --p->n);
        }
    }
}
