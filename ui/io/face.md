# 顔で出席 (`face`)

<!-- node ui/tools/build.mjs が作る。手で直さない -->

開く所: `#face`。Ostiarius 自身の画面でだけ開ける

受け取る値 (`#face?名前=値`): `id`

必須パーツ:

- `face-check`: カメラを見て、案内の通りに動くと、出席が記録されます。

## 読む

### `attend.face`

顔の確かめの今と、次にしてもらう動き。段は `read`。使うパーツ: `face-check`

**Ostiarius (C++) に、まだ口が無い。** 案内は今、コマを送った答えにだけ載る。カメラの部品はコマを送るだけにして、案内は宣言で見せるので、様子を読む口が要る。 想定する口: `GET /kiosk/identity/session/:id/face`

| 渡す物 | 型 | 必須 | 中身 |
|---|---|---|---|
| `id` | 文字 | 必須 | `{$props.id}` |

| 受け取って使う欄 | 型 | 必ずあるか |
|---|---|---|
| `attendance` | `recorded` `pending` (空あり) | 必ず |
| `challenge` | `blink` `turn_left` `turn_right` `nod` (空あり) | 必ず |
| `retry` | 真偽 | 必ず |
| `state` | `idle` `scanning` `challenging` `issued` `fallback` | 必ず |

断り:

- `kiosk_unauthorized`: この端末は、会場の端末として開かれていません。職員に知らせてください。
- `session_expired`: 時間が切れました。はじめの画面から、もう一度始めてください。
- `face_disabled`: 今は顔で確かめられません。パスキーを使ってください。

`retry` は、暗い、動いた、などで撮り直しが要る時に立つ。

## 移る先

`#kiosk`
