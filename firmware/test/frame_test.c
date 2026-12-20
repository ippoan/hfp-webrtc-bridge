#include <assert.h>
#include <stdio.h>

#include "../main/frame.h"

static int s_count;
static uint8_t s_type;
static uint8_t s_last[FRAME_MAX_PAYLOAD];
static size_t s_len;

static void on_frame(uint8_t type, const uint8_t *p, size_t len)
{
    s_count++;
    s_type = type;
    s_len = len;
    if (len) {
        memcpy(s_last, p, len);
    }
}

int main(void)
{
    assert(frame_crc16((const uint8_t *)"123456789", 9) == 0x29B1); // CRC-16/CCITT-FALSE の検査値

    uint8_t payload[FRAME_MAX_PAYLOAD + 1], a[FRAME_MAX_LEN], b[FRAME_MAX_LEN];
    for (size_t i = 0; i < sizeof(payload); i++) {
        payload[i] = (uint8_t)(i % 3 ? FRAME_MAGIC0 : FRAME_MAGIC1); // 先頭の印が中身に出ても壊れない
    }
    assert(frame_encode(a, 1, 0, payload, sizeof(payload)) == 0);

    static frame_parser_t p;
    size_t na = frame_encode(a, FRAME_AUDIO_UP, 7, payload, FRAME_MAX_PAYLOAD);
    size_t nb = frame_encode(b, FRAME_EVENT, 8, "\x03", 1);

    // ごみ + 2 個続き
    frame_feed(&p, (const uint8_t *)"ets Jun HHBH", 12, on_frame);
    frame_feed(&p, a, na, on_frame);
    assert(s_count == 1 && s_type == FRAME_AUDIO_UP && s_len == FRAME_MAX_PAYLOAD);
    assert(memcmp(s_last, payload, s_len) == 0);
    frame_feed(&p, b, nb, on_frame);
    assert(s_count == 2 && s_type == FRAME_EVENT && s_len == 1 && s_last[0] == 3);

    // 壊れたフレームは捨て、直後のフレームは拾う
    a[20] ^= 1;
    frame_feed(&p, a, na, on_frame);
    frame_feed(&p, b, nb, on_frame);
    assert(s_count == 3 && s_type == FRAME_EVENT);

    // 途中で切れたフレームの後ろも拾う
    na = frame_encode(a, FRAME_AUDIO_UP, 9, payload, 4);
    frame_feed(&p, a, na - 3, on_frame);
    for (int i = 0; i < 3; i++) {
        frame_feed(&p, b, nb, on_frame);
    }
    assert(s_count >= 5 && s_type == FRAME_EVENT);

    // 空の payload
    nb = frame_encode(b, FRAME_LOG, 0, NULL, 0);
    frame_feed(&p, b, nb, on_frame);
    assert(s_type == FRAME_LOG && s_len == 0 && p.n == 0);

    puts("ok");
    return 0;
}
