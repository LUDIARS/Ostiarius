# 写真の申請 (`reviews`)

<!-- node ui/tools/build.mjs が作る。手で直さない -->

審査を待っている人と、まだ顔を登録していない人です。

開く所: `#reviews`。Ostiarius 自身の画面でだけ開ける

必須パーツ:

- `review-list`: 待たせている人を見つけます。

## 読む

### `staff.current`

いま職員として確かめてあるか。段は `read`。使うパーツ: `staff-needed`

**Ostiarius (C++) に、まだ口が無い。** 今は職員の鍵を画面の変数が持ち、見出しに付けて送っている。鍵を Cookie に移し、画面は「確かめてあるか」だけを読む。 想定する口: `GET /identity/staff/current`

渡す物は無い。

| 受け取って使う欄 | 型 | 必ずあるか |
|---|---|---|
| `signedIn` | 真偽 | 必ず |

断り:

- `lan_only`: 会場のネットワークの中でだけ使えます。
- `secure_transport_required`: この開き方では使えません。職員に知らせてください。

### `review.candidates`

写真の申請を待たせている人と、まだ顔を登録していない人。段は `read`。使うパーツ: `review-list`

今の口: `GET /identity/review/candidates`

渡す物は無い。

| 受け取って使う欄 | 型 | 必ずあるか |
|---|---|---|
| `candidates[].hasPhoto` | 真偽 | 必ず |
| `candidates[].hint` | 文字 | 必ず |
| `candidates[].state` | `pending` `unregistered` | 必ず |
| `candidates[].userId` | 文字 | 必ず |
| `rosterAvailable` | 真偽 | 必ず |

1 件も無い時: 「当たる人はいません。」

断り:

- `staff_unauthorized`: 職員の確かめが切れました。もう一度、職員のパスキーで確かめてください。
- `lan_only`: 会場のネットワークの中でだけ使えます。
- `secure_transport_required`: この開き方では使えません。職員に知らせてください。

## 移る先

`#review`、`#staff`
