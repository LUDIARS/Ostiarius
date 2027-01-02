# ログインの確かめ (`mfa`)

<!-- node ui/tools/build.mjs が作る。手で直さない -->

ほかの端末でログインしている人が、この会場にいる事を確かめます。

開く所: `#mfa`。Ostiarius 自身の画面でだけ開ける

受け取る値 (`#mfa?名前=値`): `id`、`face`

必須パーツ:

- `mfa-pick`: 頼んだ本人かどうかを、自分で確かめてから進みます。
- `mfa-confirm`: 顔かパスキーで、本人だと答えます。

## 読む

### `mfa.current`

この端末で確かめるのを待っている、ログインの依頼。1 度に 1 件だけ。段は `read`。使うパーツ: `mfa-pick`

今の口: `GET /kiosk/mfa/current`

渡す物は無い。

| 受け取って使う欄 | 型 | 必ずあるか |
|---|---|---|
| `session` | 組 (空あり) | 必ず |
| `session.sessionId` | 文字 | 無い時がある |

断り:

- `kiosk_unauthorized`: この端末は、会場の端末として開かれていません。職員に知らせてください。

### `mfa.result`

ログインの依頼 1 件の結果。段は `read`。使うパーツ: `mfa-confirm`

今の口: `GET /api/mfa/onsite/sessions/:sessionId`

| 渡す物 | 型 | 必須 | 中身 |
|---|---|---|---|
| `sessionId` | 文字 | 必須 | `{$props.session}` |

| 受け取って使う欄 | 型 | 必ずあるか |
|---|---|---|
| `error` | 文字 | 無い時がある |
| `state` | `waiting` `submitted` `rejected` `expired` | 必ず |

断り:

- `lan_required`: 会場のネットワークの中でだけ使えます。
- `session_not_found`: この依頼は見つかりません。ログインの画面からやり直してください。

### `attend.face`

顔の確かめの今と、次にしてもらう動き。段は `read`。使うパーツ: `mfa-face`

**Ostiarius (C++) に、まだ口が無い。** 案内は今、コマを送った答えにだけ載る。カメラの部品はコマを送るだけにして、案内は宣言で見せるので、様子を読む口が要る。 想定する口: `GET /kiosk/identity/session/:id/face`

| 渡す物 | 型 | 必須 | 中身 |
|---|---|---|---|
| `id` | 文字 | 必須 | `{$props.face}` |

| 受け取って使う欄 | 型 | 必ずあるか |
|---|---|---|
| `challenge` | `blink` `turn_left` `turn_right` `nod` (空あり) | 必ず |
| `retry` | 真偽 | 必ず |
| `state` | `idle` `scanning` `challenging` `issued` `fallback` | 必ず |

断り:

- `kiosk_unauthorized`: この端末は、会場の端末として開かれていません。職員に知らせてください。
- `session_expired`: 時間が切れました。はじめの画面から、もう一度始めてください。
- `face_disabled`: 今は顔で確かめられません。パスキーを使ってください。

`retry` は、暗い、動いた、などで撮り直しが要る時に立つ。

## 行う

### `attend.start`

出席の確かめを 1 回始める。60 秒動きが無いと終わる。段は `write`。使うパーツ: `mfa-confirm`

今の口: `POST /kiosk/identity/session`

| 渡す物 | 型 | 必須 | 中身 |
|---|---|---|---|
| `purpose` | `verify` `enroll` | 必須 | `verify` |

| 受け取って使う欄 | 型 | 必ずあるか |
|---|---|---|
| `sessionId` | 文字 | 必ず |

断り:

- `kiosk_unauthorized`: この端末は、会場の端末として開かれていません。職員に知らせてください。
- `bad_request`: 送った中身の形が違います。はじめからやり直してください。
- `nonce_required`: はじめの画面から、もう一度始めてください。
- `nonce_rejected`: 時間が空きすぎました。もう一度押してください。
- `rate_limited`: 続けて押しすぎています。少し待ってください。

今の画面は、先に `POST /api/lan/nonce` で 1 回きりの番号を取り、見出しに付けて送る。画面の口ではサーバの中で済ませる。

## 移る先

`#kiosk`、`#mfa`
