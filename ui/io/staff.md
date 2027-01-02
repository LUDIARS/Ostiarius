# 職員 (`staff`)

<!-- node ui/tools/build.mjs が作る。手で直さない -->

職員だけが使います。使い終わったら、職員の操作を終えてください。

開く所: `#staff`、メニューにある。Ostiarius 自身の画面でだけ開ける

必須パーツ:

- `staff-sign`: 職員だけが、顔の登録と審査をできるようにします。

## 読む

### `staff.current`

いま職員として確かめてあるか。段は `read`。使うパーツ: `staff-sign`

**Ostiarius (C++) に、まだ口が無い。** 今は職員の鍵を画面の変数が持ち、見出しに付けて送っている。鍵を Cookie に移し、画面は「確かめてあるか」だけを読む。 想定する口: `GET /identity/staff/current`

渡す物は無い。

| 受け取って使う欄 | 型 | 必ずあるか |
|---|---|---|
| `expiresAt` | 時刻 (ミリ秒) (空あり) | 必ず |
| `signedIn` | 真偽 | 必ず |

断り:

- `lan_only`: 会場のネットワークの中でだけ使えます。
- `secure_transport_required`: この開き方では使えません。職員に知らせてください。

## 行う

### `staff.sign-out`

職員の操作を終える。段は `write`。使うパーツ: `staff-sign`

**Ostiarius (C++) に、まだ口が無い。** 今は読み直すと鍵が消えるが、Cookie に移すと 10 分残る。人が替わる端末なので、終える操作が要る。 想定する口: `POST /identity/staff/sign-out`

渡す物は無い。

答えの中身は使わない。行えたかどうかだけを見る。

断り:

- `lan_only`: 会場のネットワークの中でだけ使えます。
- `secure_transport_required`: この開き方では使えません。職員に知らせてください。

## 移る先

`#enroll`、`#reviews`
