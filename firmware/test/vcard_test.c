#include <assert.h>
#include <stdio.h>

#include "../main/vcard.h"

static char s_out[512];

static void on_call(const char *time, const char *number)
{
    size_t n = strlen(s_out);
    snprintf(s_out + n, sizeof(s_out) - n, "%s,%s|", time, number);
}

int main(void)
{
    const char *in =
        "BEGIN:VCARD\r\nVERSION:2.1\r\nFN;CHARSET=UTF-8:山田: 太郎\r\nN:TEL:x\r\nTEL;X-0:09012345678\r\n"
        "X-IRMC-CALL-DATETIME;RECEIVED:20261220T160530\r\nEND:VCARD\r\n"
        // 非通知 (番号が空)。前の人の番号が残らないこと
        "BEGIN:VCARD\r\nVERSION:2.1\r\nN:\r\nTEL;X-0:\r\nX-IRMC-CALL-DATETIME;MISSED:20261220T170000Z\r\nEND:VCARD\r\n"
        // TEL の行が無い。長すぎる行があってもずれない
        "BEGIN:VCARD\r\nNOTE:xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"
        "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\r\nTELEX:1\r\nEND:VCARD\r\n";
    const char *want = "20261220T160530,09012345678|20261220T170000Z,|,|";

    for (size_t step = 1; step < 80; step++) { // どこで切れて届いても同じ結果になる
        vcard_parser_t p = {0};
        s_out[0] = '\0';
        for (size_t i = 0, len = strlen(in); i < len; i += step) {
            vcard_feed(&p, in + i, len - i < step ? len - i : step, on_call);
        }
        assert(strcmp(s_out, want) == 0);
    }
    puts("ok");
    return 0;
}
