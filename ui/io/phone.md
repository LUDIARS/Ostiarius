# 自分のスマホで出席 (`phone`)

<!-- node ui/tools/build.mjs が作る。手で直さない -->

受付の端末を使わずに、自分のスマホで出席するしかたです。

開く所: `#phone`、メニューにある

必須パーツ:

- `phone-guide`: 会場の Wi-Fi につなぎ、使えるやり方を知ります。

## 読む

### `phone.get`

自分のスマホで出席する時の、この会場の使い方。段は `read`。使うパーツ: `phone-guide`

**Ostiarius (C++) に、まだ口が無い。** 今は HTML に埋め込んでいて、Wi-Fi の名前と、使える方法を読む口が無い。 想定する口: `GET /mobile-checkin/settings`

渡す物は無い。

| 受け取って使う欄 | 型 | 必ずあるか |
|---|---|---|
| `passwordOpen` | 真偽 | 必ず |
| `wifiSsid` | 文字 (空あり) | 必ず |

Wi-Fi のパスワードは返さない。QR の絵 (`GET /mobile-checkin/wifi-qr.png`) にだけ入る。

## 移る先

`/mobile-checkin`
