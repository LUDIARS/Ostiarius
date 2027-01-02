# パスキーの登録 (`passkey-register`)

<!-- node ui/tools/build.mjs が作る。手で直さない -->

開く所: `#passkey-register`。Ostiarius 自身の画面でだけ開ける

必須パーツ:

- `passkey-register`: 次からパスキーで出席できるようにします。

## 読む

### `attend.register-hint`

自分の端末のパスキーを登録するページの道。段は `read`。使うパーツ: `passkey-register`

今の口: `GET /kiosk/identity/passkey/register-hint`

渡す物は無い。

| 受け取って使う欄 | 型 | 必ずあるか |
|---|---|---|
| `registerUrl` | 文字 | 必ず |

断り:

- `kiosk_unauthorized`: この端末は、会場の端末として開かれていません。職員に知らせてください。

## 移る先

`#kiosk`
