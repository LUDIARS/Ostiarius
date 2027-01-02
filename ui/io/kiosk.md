# 出席 (`kiosk`)

<!-- node ui/tools/build.mjs が作る。手で直さない -->

会場の端末の、はじめの画面です。

開く所: `#kiosk`、メニューにある。Ostiarius 自身の画面でだけ開ける

必須パーツ:

- `attend-start`: 来た人が、1 回押すだけで出席を始めます。
- `mfa-notice`: ログインの確かめを待っている人に、ここで気づいてもらいます。

## 読む

### `mfa.current`

この端末で確かめるのを待っている、ログインの依頼。1 度に 1 件だけ。段は `read`。使うパーツ: `mfa-notice`

今の口: `GET /kiosk/mfa/current`

渡す物は無い。

| 受け取って使う欄 | 型 | 必ずあるか |
|---|---|---|
| `session` | 組 (空あり) | 必ず |
| `session.expiresAt` | 時刻 (ミリ秒) | 無い時がある |

断り:

- `kiosk_unauthorized`: この端末は、会場の端末として開かれていません。職員に知らせてください。

## 行う

### `attend.start`

出席の確かめを 1 回始める。60 秒動きが無いと終わる。段は `write`。使うパーツ: `attend-start`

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

`#face`、`#mfa`、`#nearby`、`#passkey`、`#passkey-register`
