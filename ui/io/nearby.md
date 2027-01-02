# 近くのスマホで入る (`nearby`)

<!-- node ui/tools/build.mjs が作る。手で直さない -->

開く所: `#nearby`。Ostiarius 自身の画面でだけ開ける

受け取る値 (`#nearby?名前=値`): `id`

必須パーツ:

- `nearby-check`: QR を読まずに、持っているスマホで本人だと確かめます。

## 読む

### `attend.nearby-ready`

近くのスマホで確かめる用意が、この端末にあるか。段は `read`。使うパーツ: `nearby-check`

今の口: `GET /kiosk/proximity/capabilities`

渡す物は無い。

| 受け取って使う欄 | 型 | 必ずあるか |
|---|---|---|
| `felica` | 真偽 | 必ず |
| `passkey` | 真偽 | 必ず |

断り:

- `kiosk_unauthorized`: この端末は、会場の端末として開かれていません。職員に知らせてください。
- `lan_only`: 会場のネットワークの中でだけ使えます。
- `secure_transport_required`: この開き方では使えません。職員に知らせてください。

### `attend.session`

出席の確かめの様子。段は `read`。使うパーツ: `nearby-check`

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
