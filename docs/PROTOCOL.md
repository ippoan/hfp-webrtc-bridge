# シリアルのフレーム (ESP32 と PC の間)

USB シリアルで使う。実装は `firmware/main/frame.h`、値の正本もそちらと `hfp.h`。

| 位置 | 長さ | 中身 |
|---|---|---|
| 0 | 2 | `48 42` ("HB") |
| 2 | 1 | 種類 |
| 3 | 1 | 通し番号 (0〜255 で回る。抜けの検出用) |
| 4 | 2 | payload の長さ (little endian、最大 512) |
| 6 | n | payload |
| 6+n | 2 | CRC-16/CCITT-FALSE (little endian)。位置 2 から payload の終わりまで |

500000 bps 8N1 (ATOM の USB 変換チップは 921600 bps だと化ける)。起動直後は ROM の出力 (115200 bps) が混じるので、印と CRC で読み飛ばす

| 種類 | 向き | payload |
|---|---|---|
| `0x01` AUDIO_UP | ESP32 → | 相手の声。s16le 8 kHz モノラル、ふつう 20 ms = 320 バイト |
| `0x02` EVENT | ESP32 → | 1 バイト目がイベント |
| `0x03` LOG | ESP32 → | ログの文字列 |
| `0x81` AUDIO_DOWN | → ESP32 | こちらの声。形は AUDIO_UP と同じ |
| `0x82` COMMAND | → ESP32 | 1 バイト目が命令 |

| イベント | |
|---|---|
| 1 PHONE_CONNECTED / 2 PHONE_DISCONNECTED | 携帯とつながった / 切れた |
| 3 RINGING | 着信中 |
| 4 CALLER_ID | 続けて電話番号 (ASCII)。届かないこともある |
| 5 CALL_ACTIVE / 6 CALL_ENDED | 通話開始 / 終了 (不在・拒否も 6) |
| 7 AUDIO_ON / 8 AUDIO_OFF | 音声の通り道が開いた / 閉じた |

| 命令 | |
|---|---|
| 1 ANSWER | 応答 (着信中だけ効く) |
| 2 HANGUP | 着信中なら拒否、通話中なら切る |

今の状態を問い合わせる命令はまだ無い。途中からつないだ相手は次のイベントまで状態が分からない (TODO)。

## PC 側の注意

- USB シリアル変換チップ経由 (無印 ESP32 はネイティブ USB を持たない)。ポートを開くときの DTR / RTS で
  ESP32 が再起動することがある
- AUDIO_DOWN は 20 ms ごとに送り続ける。ESP32 がためるのは最大 200 ms で、あふれた分は捨て、足りない間は無音になる
- alc-app の `useSerialArbiter` は 115200 bps で `DEVICE` と聞いて機種を見分ける。このファームは答えないので、
  同じ画面に載せるなら見分け方を足す
