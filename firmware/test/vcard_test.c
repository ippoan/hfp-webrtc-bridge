#include <stdio.h>

#include "../main/vcard.h"

static char s_out[4096];

static void on_call(const char *time, const char *number, const char *name)
{
    size_t n = strlen(s_out);
    snprintf(s_out + n, sizeof(s_out) - n, "%s,%s,%s|", time, number, name);
}

static char s_in[8192], s_want[4096];

static void add(char *buf, size_t size, const char *s)
{
    size_t n = strlen(buf);
    snprintf(buf + n, size - n, "%s", s);
}

static void repeat(char *buf, size_t size, const char *s, int count)
{
    while (count--) {
        add(buf, size, s);
    }
}

// 1 件分の vCard。props は BEGIN と END のあいだの行
static void card(const char *props, const char *want)
{
    add(s_in, sizeof(s_in), "BEGIN:VCARD\r\n");
    add(s_in, sizeof(s_in), props);
    add(s_in, sizeof(s_in), "END:VCARD\r\n");
    add(s_want, sizeof(s_want), want);
}

#define IN(s) add(s_in, sizeof(s_in), s)
#define WANT(s) add(s_want, sizeof(s_want), s)

int main(void)
{
    // (h) 今までの形。名前の中の ':' はそのまま
    card("VERSION:2.1\r\nFN;CHARSET=UTF-8:山田: 太郎\r\nN:TEL:x\r\nTEL;X-0:09012345678\r\n"
         "X-IRMC-CALL-DATETIME;RECEIVED:20261220T160530\r\n",
         "20261220T160530,09012345678,山田: 太郎|");
    // 非通知 (番号が空)。前の人の番号と名前が残らないこと
    card("VERSION:2.1\r\nN:\r\nTEL;X-0:\r\nX-IRMC-CALL-DATETIME;MISSED:20261220T170000Z\r\n", "20261220T170000Z,,|");
    // TEL の行が無い。長すぎる行があってもずれない
    IN("BEGIN:VCARD\r\nNOTE:");
    repeat(s_in, sizeof(s_in), "x", 500);
    IN("\r\nTELEX:1\r\nEND:VCARD\r\n");
    WANT(",,|");

    // (a) 2.1 の CHARSET=UTF-8
    card("VERSION:2.1\r\nFN;CHARSET=UTF-8:山田太郎\r\nN;CHARSET=UTF-8:山田;太郎;;;\r\nTEL;CELL:09011112222\r\n"
         "X-IRMC-CALL-DATETIME;RECEIVED:20261220T080000\r\n",
         "20261220T080000,09011112222,山田太郎|");
    // (b) 2.1 の QUOTED-PRINTABLE。行末の '=' で次の行に続く (文字の途中で分かれてもよい)
    card("VERSION:2.1\r\nFN;CHARSET=UTF-8;ENCODING=QUOTED-PRINTABLE:=E5=B1=B1=E7=\r\n=94=B0 =E5=A4=AA=\r\n=E9=83=8E\r\n"
         "TEL;CELL:09033334444\r\nX-IRMC-CALL-DATETIME;MISSED:20261220T090000\r\n",
         "20261220T090000,09033334444,山田 太郎|");
    // (c) 3.0 の折り返し。先頭の 1 文字 (空白かタブ) だけを除く。文字の途中で折れてもよい
    card("VERSION:3.0\r\nFN:山\xE7\x94\r\n \xB0\r\n  太\r\n\t郎\r\nTEL;TYPE=CELL:09055556666\r\n"
         "X-IRMC-CALL-DATETIME;TYPE=RECEIVED:20261220T100000\r\n",
         "20261220T100000,09055556666,山田 太郎|");
    // (d) FN が無く N だけ。3.0 のエスケープを戻す
    card("VERSION:3.0\r\nN:山田\\;本家;太郎;;;\r\nTEL:0311112222\r\nX-IRMC-CALL-DATETIME:20261220T110000\r\n",
         "20261220T110000,0311112222,山田;本家 太郎|");
    card("VERSION:2.1\r\nFN:\r\nN:;太郎;;;\r\nTEL:0311113333\r\nX-IRMC-CALL-DATETIME:20261220T111000\r\n",
         "20261220T111000,0311113333,太郎|");
    card("VERSION:2.1\r\nN;ENCODING=QUOTED-PRINTABLE;CHARSET=UTF-8:=E5=B1=B1=E7=94=B0;\r\nTEL:0311114444\r\n"
         "X-IRMC-CALL-DATETIME:20261220T112000\r\n",
         "20261220T112000,0311114444,山田|");
    // (e) 連絡先に無い (FN も N も空)
    card("VERSION:3.0\r\nFN:\r\nN:;;;;\r\nTEL:09077778888\r\nX-IRMC-CALL-DATETIME:20261220T120000\r\n",
         "20261220T120000,09077778888,|");
    // UTF-8 でない CHARSET は名前を空に
    card("VERSION:2.1\r\nFN;CHARSET=SHIFT_JIS:\x8E\x52\r\nN;CHARSET=SHIFT_JIS:\x8E\x52;\r\nTEL:09077779999\r\n"
         "X-IRMC-CALL-DATETIME:20261220T121000\r\n",
         "20261220T121000,09077779999,|");

    // (f) 100 バイトを超える名前は、UTF-8 の文字の途中で切らない
    IN("BEGIN:VCARD\r\nVERSION:3.0\r\nFN:");
    repeat(s_in, sizeof(s_in), "あ", 40); // 120 バイト → 33 文字 (99 バイト)
    IN("\r\nTEL:1\r\nEND:VCARD\r\n");
    WANT(",1,");
    repeat(s_want, sizeof(s_want), "あ", 33);
    WANT("|");
    IN("BEGIN:VCARD\r\nVERSION:3.0\r\nFN:a");
    repeat(s_in, sizeof(s_in), "😀", 26); // 1 + 104 バイト → 1 + 24 文字 (97 バイト)
    IN("\r\nTEL:2\r\nEND:VCARD\r\n");
    WANT(",2,a");
    repeat(s_want, sizeof(s_want), "😀", 24);
    WANT("|");
    IN("BEGIN:VCARD\r\nVERSION:3.0\r\nFN:");
    repeat(s_in, sizeof(s_in), "😀", 25); // ちょうど 100 バイトは全部残る
    IN("\r\nTEL:3\r\nEND:VCARD\r\n");
    WANT(",3,");
    repeat(s_want, sizeof(s_want), "😀", 25);
    WANT("|");
    IN("BEGIN:VCARD\r\nVERSION:2.1\r\nFN;CHARSET=UTF-8;ENCODING=QUOTED-PRINTABLE:");
    repeat(s_in, sizeof(s_in), "=E3=81=82", 20);
    IN("=\r\n");
    repeat(s_in, sizeof(s_in), "=E3=81=82", 20); // 40 文字 (120 バイト)。続き行をまたいでも 33 文字
    IN("\r\nTEL:4\r\nEND:VCARD\r\n");
    WANT(",4,");
    repeat(s_want, sizeof(s_want), "あ", 33);
    WANT("|");
    // 行バッファからあふれた名前も、文字の途中で切らず、次の行はずれない
    IN("BEGIN:VCARD\r\nVERSION:3.0\r\nFN:");
    repeat(s_in, sizeof(s_in), "い", 200);
    IN("\r\nTEL:5\r\nX-IRMC-CALL-DATETIME:20261220T130000\r\nEND:VCARD\r\n");
    WANT("20261220T130000,5,");
    repeat(s_want, sizeof(s_want), "い", 33);
    WANT("|");

    // (g) 名前の ',' と改行・制御文字は空白に
    card("VERSION:2.1\r\nFN:山田,太郎\r\nTEL:6\r\n", ",6,山田 太郎|");
    card("VERSION:3.0\r\nFN:山田\\, 太郎\\n様\r\nTEL:7\r\n", ",7,山田  太郎 様|");
    card("VERSION:2.1\r\nFN;CHARSET=UTF-8;ENCODING=QUOTED-PRINTABLE:a=0D=0Ab=09c=2Cd\r\nTEL:8\r\n", ",8,a  b c d|");

    size_t len = strlen(s_in);
    for (size_t step = 1; step < len; step += step < 100 ? 1 : 37) { // どこで切れて届いても同じ結果になる
        vcard_parser_t p = {0};
        s_out[0] = '\0';
        for (size_t i = 0; i < len; i += step) {
            vcard_feed(&p, s_in + i, len - i < step ? len - i : step, on_call);
        }
        if (strcmp(s_out, s_want) != 0) {
            printf("step %zu\n got: %s\nwant: %s\n", step, s_out, s_want);
            return 1;
        }
    }
    puts("ok");
    return 0;
}
