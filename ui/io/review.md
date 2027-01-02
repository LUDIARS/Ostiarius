# 申請 1 件 (`review`)

<!-- node ui/tools/build.mjs が作る。手で直さない -->

開く所: `#review`。Ostiarius 自身の画面でだけ開ける

受け取る値 (`#review?名前=値`): `userId`

必須パーツ:

- `review-person`: 写真と、目の前の本人を見比べます。
- `review-again`: 撮り直して、確かな顔で認めます。
- `review-decide`: 写真のまま認めるか、訳を書いて断ります。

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

写真の申請を待たせている人と、まだ顔を登録していない人。段は `read`。使うパーツ: `review-decide`、`review-person`

今の口: `GET /identity/review/candidates`

渡す物は無い。

| 受け取って使う欄 | 型 | 必ずあるか |
|---|---|---|
| `candidates[].hasPhoto` | 真偽 | 必ず |
| `candidates[].hint` | 文字 | 必ず |
| `candidates[].state` | `pending` `unregistered` | 必ず |
| `candidates[].userId` | 文字 | 必ず |

1 件も無い時: 「この人の申請は、もうありません。」、「写真の申請はありません。」

断り:

- `staff_unauthorized`: 職員の確かめが切れました。もう一度、職員のパスキーで確かめてください。
- `lan_only`: 会場のネットワークの中でだけ使えます。
- `secure_transport_required`: この開き方では使えません。職員に知らせてください。

### `enroll.current`

この職員が進めている、顔の登録の今。段は `read`。使うパーツ: `enroll-capture`、`enroll-consent`、`review-again`

**Ostiarius (C++) に、まだ口が無い。** 登録の番号、同意の文、撮れた枚数は今、画面の変数にだけある。撮影は部品が送るので、進み具合を読む口が要る。 想定する口: `GET /identity/enroll/current`

渡す物は無い。

| 受け取って使う欄 | 型 | 必ずあるか |
|---|---|---|
| `consentText` | 文字 (空あり) | 必ず |
| `enrollId` | 文字 (空あり) | 必ず |
| `hint` | 文字 (空あり) | 必ず |
| `nextPose` | `front` `left` `right` `up` `glasses` `noglasses` (空あり) | 必ず |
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

### `review.start-again`

撮り直して登録するために、生徒の認証コードを確かめる。段は `human`。行う前に確かめる。使うパーツ: `review-again`

今の口: `POST /identity/review/reenroll/start`

| 渡す物 | 型 | 必須 | 中身 |
|---|---|---|---|
| `studentAuthCode` | 文字 | 必須 | 入力欄「生徒の認証コード」 |
| `userId` | 文字 | 必須 | `{$props.userId}` |

答えの中身は使わない。行えたかどうかだけを見る。

断り:

- `staff_unauthorized`: 職員の確かめが切れました。もう一度、職員のパスキーで確かめてください。
- `lan_only`: 会場のネットワークの中でだけ使えます。
- `secure_transport_required`: この開き方では使えません。職員に知らせてください。
- `student_auth_failed`: 生徒の認証コードを確かめられません。新しいコードを出してもらってください。
- `consent_policy_unavailable`: 同意の文を読めません。通信を確かめて、少し待ってから始めてください。認証コードは使われていません。
- `bad_request`: 送った中身の形が違います。はじめからやり直してください。
- `student_mismatch`: このコードは、選んだ生徒の物ではありません。

### `review.approve`

顔の登録を認める。撮り直した顔か、出された写真のどちらかを使う。段は `human`。行う前に確かめる。使うパーツ: `review-again`、`review-decide`

今の口: `POST /identity/review/approve`

| 渡す物 | 型 | 必須 | 中身 |
|---|---|---|---|
| `userId` | 文字 | 必須 | `{$props.userId}`、`{userId}` |
| `mode` | `reenroll` `promote-photo` | 必須 | `reenroll`、`promote-photo` |
| `enrollId` | 文字 | 任意 | `{$reads.now.enrollId}` |

答えの中身は使わない。行えたかどうかだけを見る。

断り:

- `staff_unauthorized`: 職員の確かめが切れました。もう一度、職員のパスキーで確かめてください。
- `lan_only`: 会場のネットワークの中でだけ使えます。
- `secure_transport_required`: この開き方では使えません。職員に知らせてください。
- `bad_request`: 送った中身の形が違います。はじめからやり直してください。
- `enrollment_required`: 先に、撮り直しを終えてください。
- `insufficient_shots`: 枚数が足りません。続けて撮ってください。
- `pending_not_found`: この人の写真の申請は、もうありません。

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

### `review.reject`

写真の申請を断る。写真と顔のデータは、この端末から消える。段は `human`。行う前に確かめる。使うパーツ: `review-decide`

今の口: `POST /identity/review/reject`

| 渡す物 | 型 | 必須 | 中身 |
|---|---|---|---|
| `reason` | 文字、256 文字まで | 必須 | 入力欄「断る訳」 |
| `userId` | 文字 | 必須 | `{userId}` |

答えの中身は使わない。行えたかどうかだけを見る。

断り:

- `staff_unauthorized`: 職員の確かめが切れました。もう一度、職員のパスキーで確かめてください。
- `lan_only`: 会場のネットワークの中でだけ使えます。
- `secure_transport_required`: この開き方では使えません。職員に知らせてください。
- `bad_request`: 送った中身の形が違います。はじめからやり直してください。
- `reason_required`: 断る訳を書いてください。
- `reason_too_long`: 断る訳は 256 文字までです。
- `pending_not_found`: この人の写真の申請は、もうありません。

## 移る先

`#reviews`、`#staff`
