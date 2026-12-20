# hfp-webrtc-bridge

Android 携帯に**ハンズフリー機器 (Bluetooth HFP) としてつながる ESP32** で通話の音声を取り出し、
離れた端末のブラウザから WebRTC で電話に出られるようにする。

**今は雛形。** ファームはビルドが通るところまでで、実機では一度も動かしていない。サーバーとブラウザ側は置き場所だけ。

## ⚠ 使い始める前に確認すること (未了)

**キャリアの規約を確認していない。** 携帯の通話を中継機器に通し、インターネット越しに別の人が話すことが、
契約中のキャリアの約款・利用規約で認められるかは未確認。**確認が済むまで実際の回線で業務に使わない。**

- 確認する相手: 携帯の契約キャリア (法人契約なら法人窓口)
- 確認すること: 通話を機器で中継すること / 契約者以外が遠隔で応答すること / 音声定額の対象になるか
- 確認日・相手・回答をここに追記する: (未記入)

認められない場合の代わりは、携帯から転送電話で SIP の番号へ回す構成 (ESP32 は要らない)。

## 構成

```
                                        ┌ (a) Wi-Fi / WebSocket ─ サーバー ─ WebRTC ┐
相手 ─ 携帯網 ─ Android 携帯 ─ HFP ─ ESP32 ┤                                           ├ 離れた端末のブラウザ
                                        └ (b) USB ─ PC の Chrome (Web Serial) ─ WebRTC ┘
```

| | (a) Wi-Fi + WebSocket | (b) USB + Web Serial |
|---|---|---|
| 携帯のそばに要るもの | ESP32 と電源だけ | ESP32 と、Chrome を開いたままの PC |
| WebRTC にする場所 | サーバー (`server/`) | その PC のブラウザ (`web/`) |
| 音声の通り道 | サーバーを必ず通る | 直接 (P2P)。届かないときだけ TURN |
| ESP32 の負担 | 大きい。Bluetooth と Wi-Fi が 1 つのアンテナを分け合い、音切れの恐れ。TLS でメモリも使う | 小さい |
| 認証 | ESP32 に鍵を持たせる設計が要る (未定) | PC のログインに乗れる |
| 似た既存の作り | なし | 静脈端末の USB シリアル (alc-app の `useSerialArbiter` / `useVeinSerial`) |

**(b) から進める** (2026-12-20 決定。携帯を置く場所に Chrome を開いたままにできる PC があるため)。(a) は案として残す。
ファームは送り先だけを差し替える形 (`link_usb.c` / `link_ws.c`) で、フレームは共通
([docs/PROTOCOL.md](docs/PROTOCOL.md))。

### 着信の流れ (想定)

1. 携帯が鳴る → ESP32 が `RINGING` を送る (番号通知があれば `CALLER_ID` も)
2. (a) はサーバー、(b) は PC のブラウザからサーバーを経由して、FCM で離れた Android に着信画面を出す
3. 離れた人が「出る」を押す → WebRTC がつながる → ESP32 に `ANSWER` → 携帯が応答
4. どちらかが切る → `HANGUP` / `CALL_ENDED`

**ESP32 は自動では応答しない。** 遠隔の人が出たときだけ応答する。

着信画面は [alc-devices-worker](https://github.com/ippoan/alc-devices-worker) の `POST /devices/fcm-notify-call` と同じ考え方。
ただし**そのまま呼んではいけない**: あの口は全テナントの「着信を受ける」端末すべてに送る (点呼の呼び出し用)。
電話の着信には、宛先を絞った別の口が要る。

## 前提

- **Bluetooth Classic を持つ無印 ESP32 だけ**: M5Stack Core2 / Basic、ATOM Lite、ATOM Echo など。
  **S3 / C3 / C6 / P4 は Bluetooth Classic が無いので対象外**
- **実機の機種は未定。** そのためボタン・画面・LED・PSRAM は使っていない。flash 4 MB を前提にしている
- 携帯は Android、登録 (ペアリング) は 1 台
- 音声は CVSD (8 kHz)。HD 音質 (mSBC 16 kHz) は後回し
- (b) の PC は Web Serial が使える Chrome / Edge
- 通話は録音しない。電話番号は個人情報なので ESP32 のログに出さない

## 置き場所

| | |
|---|---|
| `firmware/` | ESP32 のファーム (ESP-IDF v5.5)。`hfp.c` = 携帯側、`link_*.c` = 送り先、`main.c` = つなぎ |
| `server/` | サーバー側 (未実装)。[server/README.md](server/README.md) |
| `web/` | ブラウザ側 (未実装)。[web/README.md](web/README.md) |
| `docs/PROTOCOL.md` | ESP32 と相手の間のフレーム |

## 書き込みと公開

**書き込みページ: https://ippoan.github.io/hfp-webrtc-bridge/** (USB 版。PC の Chrome / Edge)

PR は `build` (テストと 2 つの版のビルド) が通ると自動でマージされ、main の最新がこのページに出る。
まだマージしたくない PR は draft にする。

## ビルド

```sh
cd firmware
idf.py build                          # (b) USB 版 (既定)
idf.py -p PORT flash

# (a) Wi-Fi 版。SSID と URL は menuconfig の「HFP bridge」で入れる (sdkconfig は git に入らない)
idf.py -B build-ws -D SDKCONFIG=build-ws/sdkconfig -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.ws' menuconfig build

test/run.sh                           # フレームの読み書き (PC だけで動く)
```

起動後、携帯の Bluetooth 設定から `HFP-Bridge` を登録する。登録済みの携帯があるあいだは新しい登録を受けない
(やり直すには `idf.py erase-flash`)。

## 確認の状態 (2026-12-20)

- 済み: USB 版・Wi-Fi 版のビルド (ESP-IDF v5.5.3)、フレームのテスト
- 未確認: 書き込みと起動、携帯との登録、着信の応答、音声の両方向、Wi-Fi と同時に動かしたときの音切れ

## 決めること

- キャリアの規約の確認 (上記)
- 実機の機種
- 着信を知らせる相手と、その口をどこに置くか
