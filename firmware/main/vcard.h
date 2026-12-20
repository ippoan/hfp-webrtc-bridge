// PBAP で届く通話履歴の vCard から、日時・番号・名前を取り出す。ほかは読み捨てる。
// 名前は携帯が連絡先から付けてくる FN (無い・空なら N の「姓 名」)。連絡先に無い相手は空。
// 2.1 (QUOTED-PRINTABLE の続き行) と 3.0 (行の折り返し・\ のエスケープ) の両方を読む。
// ESP-IDF に依存しない (test/vcard_test.c が PC で通す)。
#pragma once

#include <stddef.h>
#include <string.h>
#include <strings.h>

#define VCARD_NAME_MAX 100 // UTF-8 のバイト数。文字の途中では切らない

typedef struct {
    // 100 バイトの名前が QUOTED-PRINTABLE で 300 文字 + 属性でも収まる。あふれた分は捨てる
    char line[384];
    char work[384];
    size_t n;
    char last;  // 今の物理行の最後の文字 (あふれて捨てた分も含む)
    char ended; // 行が終わった。次の行が空白で始まれば折り返しとしてつなぐ
    char number[33];
    char time[17]; // 20261220T160530。UTC なら末尾に Z
    char fn[VCARD_NAME_MAX + 1];
    char nm[VCARD_NAME_MAX + 1];
} vcard_parser_t;

typedef void (*vcard_cb_t)(const char *time, const char *number, const char *name);

typedef struct {
    const char *name; // 属性の名前 (グループ名を除く)
    size_t name_len;
    const char *value;
    int qp;   // ENCODING=QUOTED-PRINTABLE
    int utf8; // CHARSET が無いか UTF-8
} vcard_prop_t;

static inline void vcard_copy(char *dst, size_t size, const char *src)
{
    size_t n = strlen(src);
    n = n < size ? n : size - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static inline int vcard_is(const char *s, size_t len, const char *lit)
{
    return len == strlen(lit) && strncasecmp(s, lit, len) == 0;
}

static inline int vcard_hex(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if ((c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f')) {
        return (c | 0x20) - 'a' + 10;
    }
    return -1;
}

// "NAME;PARAM;PARAM:value" を分ける。':' が無ければ 0
static inline int vcard_prop(const char *line, vcard_prop_t *prop)
{
    const char *colon = strchr(line, ':');
    if (!colon) {
        return 0;
    }
    const char *end = line;
    while (end < colon && *end != ';') {
        end++;
    }
    prop->name = line;
    for (const char *s = line; s < end; s++) {
        if (*s == '.') {
            prop->name = s + 1;
        }
    }
    prop->name_len = end - prop->name;
    prop->value = colon + 1;
    prop->qp = 0;
    prop->utf8 = 1;
    for (const char *s = end; s < colon;) {
        const char *e = ++s;
        while (e < colon && *e != ';') {
            e++;
        }
        size_t len = e - s;
        if (vcard_is(s, len, "ENCODING=QUOTED-PRINTABLE") || vcard_is(s, len, "QUOTED-PRINTABLE")) {
            prop->qp = 1;
        } else if (len >= 8 && strncasecmp(s, "CHARSET=", 8) == 0) {
            prop->utf8 = vcard_is(s + 8, len - 8, "UTF-8") || vcard_is(s + 8, len - 8, "UTF8");
        }
        s = e;
    }
    return 1;
}

// =XX を 1 バイトに戻す。途中で切れた =X は捨てる
static inline void vcard_unqp(char *out, size_t size, const char *in)
{
    size_t n = 0;
    while (*in && n + 1 < size) {
        int hi = in[0] == '=' ? vcard_hex(in[1]) : -1;
        int lo = hi < 0 ? -1 : vcard_hex(in[2]);
        if (lo >= 0) {
            out[n++] = (char)(hi << 4 | lo);
            in += 3;
        } else if (in[0] == '=' && (!in[1] || !in[2])) {
            break;
        } else {
            out[n++] = *in++;
        }
    }
    out[n] = '\0';
}

// 最後の文字が途中で切れていれば、その文字ごと落とす
static inline void vcard_utf8_trim(char *s)
{
    size_t n = strlen(s), i = n;
    while (i > 0 && ((unsigned char)s[i - 1] & 0xC0) == 0x80) {
        i--;
    }
    if (i == 0) {
        s[0] = '\0';
        return;
    }
    unsigned char lead = (unsigned char)s[i - 1];
    size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
    if (n - (i - 1) < need) {
        s[i - 1] = '\0';
    }
}

// \ のエスケープを戻して dst へ。is_n なら N の「姓;名」を空白でつなぐ (空の部分は飛ばす)。
// payload の区切りと衝突しないよう、`,`・改行・制御文字は空白にする
static inline void vcard_name(char *dst, size_t size, const char *s, int is_n)
{
    size_t n = 0;
    int part = 0, space = 0;
    for (; *s; s++) {
        char c = *s;
        if (c == '\\' && (s[1] == ',' || s[1] == ';' || s[1] == '\\')) {
            c = *++s;
        } else if (c == '\\' && (s[1] == 'n' || s[1] == 'N')) {
            c = '\n';
            s++;
        } else if (c == ';' && is_n) {
            if (++part >= 2) {
                break;
            }
            space = n > 0;
            continue;
        }
        if ((unsigned char)c < 0x20 || c == 0x7F || c == ',') {
            c = ' ';
        }
        if (space && n + 1 < size) {
            dst[n++] = ' ';
        }
        space = 0;
        if (n + 1 < size) {
            dst[n++] = c;
        }
    }
    dst[n] = '\0';
    vcard_utf8_trim(dst);
}

static inline void vcard_line(vcard_parser_t *p, vcard_cb_t cb)
{
    vcard_prop_t prop;
    p->line[p->n] = '\0';
    p->n = 0;
    if (!vcard_prop(p->line, &prop)) {
        return;
    }
    const char *name = prop.name;
    size_t len = prop.name_len;
    if (vcard_is(name, len, "BEGIN")) {
        p->number[0] = p->time[0] = p->fn[0] = p->nm[0] = '\0';
    } else if (vcard_is(name, len, "TEL")) {
        vcard_copy(p->number, sizeof(p->number), prop.value);
    } else if (vcard_is(name, len, "X-IRMC-CALL-DATETIME")) {
        vcard_copy(p->time, sizeof(p->time), prop.value);
    } else if (vcard_is(name, len, "FN") || vcard_is(name, len, "N")) {
        int is_n = len == 1;
        char *dst = is_n ? p->nm : p->fn;
        dst[0] = '\0';
        if (prop.utf8) {
            const char *value = prop.value;
            if (prop.qp) {
                vcard_unqp(p->work, sizeof(p->work), value);
                value = p->work;
            }
            vcard_name(dst, VCARD_NAME_MAX + 1, value, is_n);
        }
    } else if (vcard_is(name, len, "END")) {
        cb(p->time, p->number, p->fn[0] ? p->fn : p->nm);
    }
}

// 行末の '\n' を受けた。QUOTED-PRINTABLE の行末 '=' なら次の行へ続ける
static inline void vcard_eol(vcard_parser_t *p, vcard_cb_t cb)
{
    vcard_prop_t prop;
    p->line[p->n] = '\0';
    int ok = vcard_prop(p->line, &prop);
    if (ok && prop.qp && p->last == '=') {
        if (p->n > 0 && p->line[p->n - 1] == '=') {
            p->n--;
        }
    } else if (ok && vcard_is(prop.name, prop.name_len, "END")) {
        vcard_line(p, cb); // END は続かない。すぐ知らせる
    } else {
        p->ended = 1; // 折り返しかどうかは次の 1 文字で決まる
    }
    p->last = 0;
}

// 届いた分をそのまま渡す。行の途中で切れていてもよい。始める前に 0 で埋めること。
static inline void vcard_feed(vcard_parser_t *p, const char *data, size_t len, vcard_cb_t cb)
{
    while (len--) {
        char c = *data++;
        if (c == '\r') {
            continue;
        }
        if (p->ended) {
            p->ended = 0;
            if (c == ' ' || c == '\t') { // 3.0 の折り返し。先頭の 1 文字を除いてつなぐ
                continue;
            }
            vcard_line(p, cb);
        }
        if (c == '\n') {
            vcard_eol(p, cb);
        } else {
            p->last = c;
            if (p->n < sizeof(p->line) - 1) {
                p->line[p->n++] = c;
            }
        }
    }
}
