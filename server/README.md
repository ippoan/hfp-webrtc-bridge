# server (未実装)

## 役目

- 着信の通知: 宛先を絞って FCM を送る。(a)(b) の両方で要る
- WebRTC のシグナリング: (a)(b) の両方で要る。`ippoan/alc-app` の `cf-alc-signaling` が前例
- **(a) だけ**: ESP32 の WebSocket を受け、音声を WebRTC に変える

## (a) の変換の候補

Cloudflare Workers は WebRTC の音声を自分では扱えない。候補は
[Realtime SFU の WebSocket adapter](https://developers.cloudflare.com/realtime/sfu/features/media-transport-adapters/websocket-adapter/)。

- 片方向ごとに adapter が 1 つ要る (通話には 2 つ)
- SFU の側から、こちらの WebSocket へつなぎに来る。ESP32 は直接つなげないので、間に Durable Object を置く
- PCM は 48 kHz ステレオ、protobuf で包む。ESP32 の 8 kHz モノラルとの変換は Durable Object で行う

## 決めていないこと

- ESP32 の認証。**決まるまで公開の URL で受けない** (誰でも電話に出られる口になる)
