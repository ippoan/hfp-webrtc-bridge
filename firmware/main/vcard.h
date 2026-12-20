// PBAP で届く通話履歴の vCard から、番号と日時だけを取り出す。名前などは読み捨てる。
// ESP-IDF に依存しない (test/vcard_test.c が PC で通す)。
#pragma once

#include <stddef.h>
#include <string.h>
#include <strings.h>

typedef struct {
    char line[96]; // 使う行 (TEL と日時) は短い。あふれた分は捨てる
    size_t n;
    char number[33];
    char time[17]; // 20261220T160530。UTC なら末尾に Z
} vcard_parser_t;

typedef void (*vcard_cb_t)(const char *time, const char *number);

static inline void vcard_copy(char *dst, size_t size, const char *src)
{
    size_t n = strlen(src);
    n = n < size ? n : size - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static inline void vcard_line(vcard_parser_t *p, vcard_cb_t cb)
{
    const char *value = strchr(p->line, ':');
    if (!value) {
        return;
    }
    value++;
    if (strncasecmp(p->line, "BEGIN:", 6) == 0) {
        p->number[0] = p->time[0] = '\0';
    } else if (strncasecmp(p->line, "TEL", 3) == 0 && strchr(":;", p->line[3])) {
        vcard_copy(p->number, sizeof(p->number), value);
    } else if (strncasecmp(p->line, "X-IRMC-CALL-DATETIME", 20) == 0) {
        vcard_copy(p->time, sizeof(p->time), value);
    } else if (strncasecmp(p->line, "END:", 4) == 0) {
        cb(p->time, p->number);
    }
}

// 届いた分をそのまま渡す。行の途中で切れていてもよい。始める前に 0 で埋めること。
static inline void vcard_feed(vcard_parser_t *p, const char *data, size_t len, vcard_cb_t cb)
{
    while (len--) {
        char c = *data++;
        if (c == '\n') {
            p->line[p->n] = '\0';
            vcard_line(p, cb);
            p->n = 0;
        } else if (c != '\r' && p->n < sizeof(p->line) - 1) {
            p->line[p->n++] = c;
        }
    }
}
