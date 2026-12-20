# hfp-webrtc-bridge

Android 携帯に**ハンズフリー機器 (Bluetooth HFP) としてつながる ESP32** のファーム。
通話の音声と、着信・応答などの命令を、USB シリアルで PC とやり取りする。

**今は試作。** ATOM と Android 携帯で、着信に出て声を両方向に流せるところまで確かめた。

## 範囲

```
相手 ─ 携帯網 ─ Android 携帯 ─ HFP ─ ESP32 ─ USB シリアル ─ PC
                                    └─ この repo ─┘
```

この repo が持つのは ESP32 のファームと、シリアルの約束 ([docs/PROTOCOL.md](docs/PROTOCOL.md)) だけ。
PC で受けた音声を WebRTC に載せて離れた端末から電話に出る部分や、着信の通知は、別のところで作る。

- 携帯が鳴ると ESP32 が `RINGING` (携帯の MAC アドレス付き) を送る (番号通知があれば `CALLER_ID` も)
- PC が `ANSWER` を送ると携帯が応答し、音声が両方向に流れる。`HANGUP` で切る (着信中なら拒否)
- PC が `HISTORY` を送ると、携帯の着信・不在着信の履歴 (最新 50 件ずつ) を読んで送る。電話帳は読まない。携帯側で「連絡先と通話履歴」の許可が要る
- **ESP32 は自動では応答しない。** `ANSWER` が届いたときだけ応答する
- **携帯の画面で出た通話の音声は取らない。** 着信・番号・通話開始・終了の知らせだけを PC に送り、音声は携帯に返す

## 前提

- **Bluetooth Classic を持つ無印 ESP32 だけ**: M5Stack Core2 / Basic、ATOM Lite、ATOM Echo など。
  **S3 / C3 / C6 / P4 は Bluetooth Classic が無いので対象外**
- 試しているのは ATOM (ESP32-PICO-D4)。本番の機種は未定で、ボタン・画面・LED・PSRAM は使っていない。flash 4 MB を前提にしている
- 携帯は Android。ESP32 1 台につき 1 台。2 台以上は、その数だけ ESP32 を PC に挿す
- 音声は CVSD (8 kHz)。HD 音質 (mSBC 16 kHz) は後回し
- PC 側は 1500000 bps のシリアルを読み書きできればよい (ブラウザの Web Serial など)
- 電話番号は個人情報なので ESP32 のログに出さない

## 置き場所

| | |
|---|---|
| `firmware/` | ESP32 のファーム (ESP-IDF v5.5)。`hfp.c` = 携帯側、`history.c` = 通話履歴、`link.c` = USB シリアル、`main.c` = つなぎ |
| `docs/PROTOCOL.md` | シリアルのフレーム |
| `docs/index.html`、`scripts/site.py` | 書き込みページ |

## 書き込みと公開

**書き込みページ: https://ippoan.github.io/hfp-webrtc-bridge/** (PC の Chrome / Edge)

PR は `build` (テストとビルド) が通ると自動でマージされ、main の最新がこのページに出る。
まだマージしたくない PR は draft にする。

## ビルド

```sh
cd firmware
idf.py build
idf.py -p PORT flash

test/run.sh                           # フレームの読み書き (PC だけで動く)
```

起動後、携帯の Bluetooth 設定から `HFP-Bridge` を登録する。登録済みの携帯があるあいだは新しい登録を受けない。
別の携帯に替えるときや、携帯側で登録を消してしまったときは、PC から `PAIR` を送る (2 分間だけ受け付ける)。

## 確認の状態 (2026-12-20)

ATOM (ESP32-PICO-D4) で確認。

- 済み: ビルド (ESP-IDF v5.5.3)、フレームのテスト、Android 携帯との登録、再起動後の自動接続、別の携帯への入れ替え (`PAIR`)、
  `RECONNECT` / `PAIR_CANCEL` / `STATUS`、着信の知らせと番号、携帯の画面で出た通話の音声を携帯に返すこと (約 10 ms、途切れは気にならない)
- 済み: 通話履歴の読み取り (着信 50 件・不在 50 件が約 0.4 秒)。機器は ATOM 2 台 (どちらも ESP32-PICO-D4) で確認
- 済み (音声を返す形にする前の版): `ANSWER` での応答、`HANGUP`、音声の両方向 (16000 B/s のほぼ全部が届く)
- 未確認: ATOM を 2 台同時に使うこと、今の版での `ANSWER` の通話、非通知の着信、LINE などの通話アプリ、携帯が離れて切れたあとの復帰、長い通話、
  Windows の Chrome からの読み書き

## 決めること

- 本番の機種
