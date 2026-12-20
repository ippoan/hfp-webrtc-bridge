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

- 携帯を 15 台まで登録でき、PC が `HISTORY` を送ると、着信と不在着信の履歴 (最新 50 件ずつ) を順番に読んで送る。
  いつ読むか、携帯の追加 (`PAIR`) と削除 (`REMOVE`) は、すべて PC が決める
- ふだんはどの携帯ともつながず、通話には関わらない。電話帳は読まない。携帯側で「連絡先と通話履歴」の許可が要る
- `CONNECT` で 1 台とつなぎっぱなしにすると、鳴った瞬間に `RINGING` (携帯の MAC アドレス付き) と `CALLER_ID` が届く
- つなぎっぱなしのとき、PC が `ANSWER` を送ると応答し、音声が両方向に流れる。`HANGUP` で切る (着信中なら拒否)。
  ESP32 は自動では応答せず、携帯の画面で出た通話の音声は携帯に返す
- ファームは PC からシリアルで更新できる (OTA)

## 前提

- **Bluetooth Classic を持つ無印 ESP32 だけ**: M5Stack Core2 / Basic、ATOM Lite、ATOM Echo など。
  **S3 / C3 / C6 / P4 は Bluetooth Classic が無いので対象外**
- 試しているのは ATOM (ESP32-PICO-D4)。本番の機種は未定で、ボタン・画面・LED・PSRAM は使っていない。flash 4 MB を前提にしている
- 携帯は Android。登録は ESP32 1 台につき 15 台まで、つなぎっぱなしは 1 台まで
- 音声は CVSD (8 kHz)。HD 音質 (mSBC 16 kHz) は後回し
- PC 側は 1500000 bps のシリアルを読み書きできればよい (ブラウザの Web Serial など)
- 電話番号は個人情報なので ESP32 のログに出さない

## 置き場所

| | |
|---|---|
| `firmware/` | ESP32 のファーム (ESP-IDF v5.5)。`hfp.c` = 携帯側、`history.c` = 通話履歴、`ota.c` = 更新、`link.c` = USB シリアル、`main.c` = つなぎ |
| `docs/PROTOCOL.md` | シリアルのフレーム |
| `docs/index.html`、`scripts/site.py` | 書き込みページ |

## 書き込みと公開

**書き込みページ: https://ippoan.github.io/hfp-webrtc-bridge/** (PC の Chrome / Edge)

OTA に対応していない版 (2026-12-20 より前) からは、1 度だけこのページで書き込む。区画の分け方が変わるため。
「Erase device」に印を付けなければ、携帯の登録は残る。

PR は `build` (テストとビルド) が通ると自動でマージされ、main の最新がこのページに出る。
まだマージしたくない PR は draft にする。

## ビルド

```sh
cd firmware
idf.py build
idf.py -p PORT flash

test/run.sh                           # フレームの読み書き (PC だけで動く)
```

起動後、携帯の Bluetooth 設定から `HFP-Bridge` を登録する。2 台目からは PC で `PAIR` を送ってから登録する。

## 確認の状態 (2026-12-20)

ATOM (ESP32-PICO-D4) で確認。

- 済み: ビルド (ESP-IDF v5.5.3)、フレームと履歴の読み取りのテスト、2 台の登録、2 台を順番に読むこと (約 7 秒)、
  Pixel 7a の履歴 (着信 50 件・不在 50 件)、携帯からの接続をすぐ切ること、`CONNECT` / `DISCONNECT` / `PHONES` / `STATUS`
- 済み: シリアルでの更新と確定、確定せずに再起動したときの戻し、壊れたファームの拒否、更新後も携帯の登録が残ること
- 済み (1 台専用だった版): 着信の知らせと番号、`ANSWER` / `HANGUP`、音声の両方向、携帯の画面で出た通話の音声を携帯に返すこと
- 未確認: `REMOVE` で登録済みの携帯を消すこと、近くに無い携帯を飛ばすこと、3 台以上、非通知、長い通話、
  更新の確定が 10 分来ないときの戻し、Windows の Chrome からの読み書き。
  2 台目に使った携帯 (回線なし、履歴は 2024 年のみ) は、読み取りは成功するが 0 件だった。理由は不明

## 決めること

- 本番の機種
