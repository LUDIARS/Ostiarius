# スマホで出席 (`passkey`)

<!-- node ui/tools/build.mjs が作る。手で直さない -->

開く所: `#passkey`。Ostiarius 自身の画面でだけ開ける

受け取る値 (`#passkey?名前=値`): `id`

必須パーツ:

- `passkey-wait`: 自分のスマホで QR を読み、出席できたかをここで見ます。

## 読む

### `attend.session`

出席の確かめの様子。段は `read`。使うパーツ: `passkey-wait`

今の口: `GET /kiosk/identity/session/:id`

| 渡す物 | 型 | 必須 | 中身 |
|---|---|---|---|
| `id` | 文字 | 必須 | `{$props.id}` |

| 受け取って使う欄 | 型 | 必ずあるか |
|---|---|---|
| `state` | `idle` `scanning` `challenging` `issued` `fallback` | 必ず |

断り:

- `kiosk_unauthorized`: この端末は、会場の端末として開かれていません。職員に知らせてください。
- `session_expired`: 時間が切れました。はじめの画面から、もう一度始めてください。

読むだけでは、終わりの時刻は延びない。

## 移る先

`#kiosk`
