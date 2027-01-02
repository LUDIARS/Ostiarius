# 顔を登録する (`enroll`)

<!-- node ui/tools/build.mjs が作る。手で直さない -->

職員が生徒を確かめ、同意を取ってから撮ります。

開く所: `#enroll`。Ostiarius 自身の画面でだけ開ける

必須パーツ:

- `enroll-start`: 登録するのが本人だと、生徒のコードで確かめます。
- `enroll-consent`: 生徒が自分で読んで、同意します。
- `enroll-capture`: 見分けるのに要る枚数を撮ります。
- `enroll-finish`: 撮った顔を、出席で使えるようにします。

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

### `enroll.current`

この職員が進めている、顔の登録の今。段は `read`。使うパーツ: `enroll-capture`、`enroll-consent`、`enroll-finish`、`enroll-photo`、`enroll-start`

**Ostiarius (C++) に、まだ口が無い。** 登録の番号、同意の文、撮れた枚数は今、画面の変数にだけある。撮影は部品が送るので、進み具合を読む口が要る。 想定する口: `GET /identity/enroll/current`

渡す物は無い。

| 受け取って使う欄 | 型 | 必ずあるか |
|---|---|---|
| `consentText` | 文字 (空あり) | 必ず |
| `enrollId` | 文字 (空あり) | 必ず |
| `hint` | 文字 (空あり) | 必ず |
| `nextPose` | `front` `left` `right` `up` `glasses` `noglasses` (空あり) | 必ず |
| `photo` | `none` `pending` `no_face` `refused` | 必ず |
| `retry` | 真偽 | 必ず |
| `shotsDone` | 整数 | 必ず |
| `shotsRequired` | 整数 | 必ず |
| `step` | `none` `consent` `capture` `ready` | 必ず |
| `userId` | 文字 (空あり) | 必ず |

断り:

- `staff_unauthorized`: 職員の確かめが切れました。もう一度、職員のパスキーで確かめてください。
- `lan_only`: 会場のネットワークの中でだけ使えます。
- `secure_transport_required`: この開き方では使えません。職員に知らせてください。

`ready` は、要る枚数が撮れて保存できる時。

## 行う

### `enroll.start`

生徒の認証コードを確かめて、顔の登録を始める。職員だけができる。段は `human`。行う前に確かめる。使うパーツ: `enroll-start`

今の口: `POST /identity/enroll/start`

| 渡す物 | 型 | 必須 | 中身 |
|---|---|---|---|
| `studentAuthCode` | 文字 | 必須 | 入力欄「生徒の認証コード」 |

答えの中身は使わない。行えたかどうかだけを見る。

断り:

- `staff_unauthorized`: 職員の確かめが切れました。もう一度、職員のパスキーで確かめてください。
- `lan_only`: 会場のネットワークの中でだけ使えます。
- `secure_transport_required`: この開き方では使えません。職員に知らせてください。
- `student_auth_failed`: 生徒の認証コードを確かめられません。新しいコードを出してもらってください。
- `consent_policy_unavailable`: 同意の文を読めません。通信を確かめて、少し待ってから始めてください。認証コードは使われていません。
- `rate_limited`: 続けて押しすぎています。少し待ってください。

認証コードは 1 回だけ使える。答えの同意の文は、`enroll.current` でも読む。

### `enroll.consent`

生徒本人の同意を記録する。段は `human`。行う前に確かめる。使うパーツ: `enroll-consent`

今の口: `POST /identity/enroll/consent`

| 渡す物 | 型 | 必須 | 中身 |
|---|---|---|---|
| `accepted` | 真偽 | 必須 | 入力欄「中身が分かり、同意します」 |
| `enrollId` | 文字 | 必須 | `{$reads.now.enrollId}` |

答えの中身は使わない。行えたかどうかだけを見る。

断り:

- `staff_unauthorized`: 職員の確かめが切れました。もう一度、職員のパスキーで確かめてください。
- `lan_only`: 会場のネットワークの中でだけ使えます。
- `secure_transport_required`: この開き方では使えません。職員に知らせてください。
- `consent_required`: 先に、生徒の同意が要ります。
- `enroll_expired`: 登録の時間が切れました。始めからやり直してください。
- `enrollment_forbidden`: この登録は、ほかの職員が進めています。
- `consent_policy_changed`: 同意の文が新しくなりました。生徒に新しい認証コードを出してもらい、始めからやり直してください。
- `consent_record_failed`: 同意を記録できませんでした。少し待ってから、もう一度押してください。

### `enroll.cancel`

顔の登録を途中でやめる。撮った分は捨てる。段は `write`。行う前に確かめる。使うパーツ: `enroll-capture`

今の口: `DELETE /identity/enroll/:enrollId`

| 渡す物 | 型 | 必須 | 中身 |
|---|---|---|---|
| `enrollId` | 文字 | 必須 | `{$reads.now.enrollId}` |

答えの中身は使わない。行えたかどうかだけを見る。

断り:

- `staff_unauthorized`: 職員の確かめが切れました。もう一度、職員のパスキーで確かめてください。
- `lan_only`: 会場のネットワークの中でだけ使えます。
- `secure_transport_required`: この開き方では使えません。職員に知らせてください。
- `enroll_expired`: 登録の時間が切れました。始めからやり直してください。
- `enrollment_forbidden`: この登録は、ほかの職員が進めています。

### `enroll.commit`

撮った顔を、出席で使う顔として保存する。段は `human`。行う前に確かめる。使うパーツ: `enroll-finish`

今の口: `POST /identity/enroll/commit`

| 渡す物 | 型 | 必須 | 中身 |
|---|---|---|---|
| `enrollId` | 文字 | 必須 | `{$reads.now.enrollId}` |

答えの中身は使わない。行えたかどうかだけを見る。

断り:

- `staff_unauthorized`: 職員の確かめが切れました。もう一度、職員のパスキーで確かめてください。
- `lan_only`: 会場のネットワークの中でだけ使えます。
- `secure_transport_required`: この開き方では使えません。職員に知らせてください。
- `bad_request`: 送った中身の形が違います。はじめからやり直してください。
- `enroll_expired`: 登録の時間が切れました。始めからやり直してください。
- `enrollment_forbidden`: この登録は、ほかの職員が進めています。
- `consent_required`: 先に、生徒の同意が要ります。
- `insufficient_shots`: 枚数が足りません。続けて撮ってください。

## 移る先

`#staff`
