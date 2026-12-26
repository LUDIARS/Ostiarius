---
title: 職員と登録の API
type: interface
service: ostiarius
domain: face-verification
status: implemented
---

# 職員と登録の API

職員が受付端末で行う、認証、顔の登録、審査、名簿、同期の口。共通の拒否、職員の資格、本文の上限、チェーンに共通の値は
[README](README.md#共通の決まり) に置く。

ここの口は、すべて機微な経路とする。[`staff.login.begin`](#staffloginbegin) と [`staff.login.finish`](#staffloginfinish) のほかは
職員の資格 (`x-ostiarius-staff`) が要り、無ければ 401 `staff_unauthorized`。使う相手は、書いていなければ `browser` (`/kiosk` の画面)。
顔の特徴と写真は、この PC の中に封をして置き、外へ送らない。背景は [顔の登録](../feature/face-enrollment.md)、
[写真からの登録](../feature/face-photo-seeded-enrollment.md)、[職員の手続き](../feature/passkey-fallback.md)にある。

## 職員の認証

実装: `native/src/routes/staff_routes.cpp`、`native/src/face/staff_session.cpp`

### staff.login.begin

職員が、自分のパスキーの要求を受け取る。

| 項目 | 内容 |
|---|---|
| 口 | `POST /identity/staff/begin` |
| 認証と認可 | なし。職員かどうかは finish で決まる |
| 副作用 | challenge を一つ覚える |
| 回数の上限 | 共通 |

要求の本文は読まない。応答と拒否は [`checkin.passkey.begin`](checkin.md#checkinpasskeybegin) と同じ。

| 入力・状況 | 期待結果 |
|---|---|
| 公開鍵の写しがある | 200 |
| 写しが空 | 409 `no_credentials` |

### staff.login.finish

職員がパスキーで確かめ、職員の操作に使う資格を受け取る。

| 項目 | 内容 |
|---|---|
| 口 | `POST /identity/staff/finish` |
| 認証と認可 | WebAuthn の署名と、公開鍵の写しにある役割が `OSTIARIUS_STAFF_ROLES` に入っていること |
| 副作用 | challenge を使い切り、監査の記録を書き、10 分の資格を作る。出席は付かない |
| 回数の上限 | 共通 |

要求は `response:object` で、必須。[`checkin.passkey.finish`](checkin.md#checkinpasskeyfinish) と同じ。成功は 200 で、
`ok: true, staffSession:文字列`。

署名の誤りの拒否 (400 と 401) は `checkin.passkey.finish` と同じ。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 403 | `staff_role_required` | 職員の役割が無い | 役割と同期を確かめる |

| 入力・状況 | 期待結果 |
|---|---|
| 職員の正しい署名 | 200。`staffSession` を返す |
| 生徒の正しい署名 | 403 `staff_role_required`。資格を作らない |

## 名簿と出席

実装: `native/src/routes/staff_routes.cpp`、`native/src/checkin/attendance_outbox.cpp`

### staff.roster.list

職員が、この PC に顔の登録がある人を探す。

| 項目 | 内容 |
|---|---|
| 口 | `GET /identity/staff/roster?q=` |
| 認証と認可 | 職員 |
| 副作用 | なし。Cernere も呼ばない |
| 使う相手 | 公開しているリポに呼び出し元は無い |

要求は query の `q:文字列` (任意)。利用者 ID の一部と比べ、省くと全員。成功は 200 で、`users:{ userId, hint }[]`。
`hint` は `ID / <末尾 2 文字>`。登録の無い人は出ない。固有の拒否は無い。

| 入力・状況 | 期待結果 |
|---|---|
| `q` が利用者 ID の一部 | 200。一致する人だけ |
| 一致しない | 200。空の配列 |

### staff.face-photo.show

職員が、審査や本人の確認のために、一人の写真を見る。

| 項目 | 内容 |
|---|---|
| 口 | `GET /identity/face-photo/:userId` |
| 認証と認可 | 職員 |
| 副作用 | 誰が誰の写真を見たかを監査に残す |

要求は path の `userId`。成功は 200 の画像 (`image/jpeg`、`image/png`、`image/webp`)、`cache-control: private, no-store`。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 404 | `photo_not_found` | 写真が無い、封を開けない | 登録し直す |

| 入力・状況 | 期待結果 |
|---|---|
| 写真のある人 | 200 の画像。監査に `photo_view` が一件増える |
| 写真の無い人 | 404 |

### staff.attendance.override

職員が、機械で確かめられない人の出席を、理由を付けて記録する。

| 項目 | 内容 |
|---|---|
| 口 | `POST /identity/staff/override` |
| 認証と認可 | 職員 |
| 副作用 | Aedilis へ出席を送る。確かめられなければ outbox に積み、後で送り直す。監査に理由を残す |
| 使う相手 | 公開しているリポに呼び出し元は無い |
| 回数の上限 | 職員ごとに、一日 `OSTIARIUS_STAFF_OVERRIDE_DAILY_LIMIT` 回 (既定 20)。日の区切りは UTC の 0 時 |
| `timeoutMs` | 12000。Aedilis の 10 秒に 2 秒を足した |

| 項目 | 型 | 必須 | 値域 |
|---|---|---|---|
| `subjectUserId` | 文字列 | 必須 | 出席を付ける人の利用者 ID |
| `reasonCode` | 文字列 | 必須 | `camera_down`、`face_reject`、`no_device`、`other` |

```text
staff-override
├─ sign                 回数を確かめ、証明に署名する
└─ record   after sign  Aedilis が出席を記録する。だめなら outbox に積む
```

| 単位 | `after` | 必須 | 結果 | 失敗の理由 | 実行する所 | 上限の時間 |
|---|---|---|---|---|---|---|
| `sign` | - | 必須 | なし | 下の拒否。受付の前に拒む | 自分 | 2 秒 |
| `record` | `sign` | 任意 | `status` | [出席の送信](checkin.md#出席の証明と送信)と同じ。残る副作用は `partial` (outbox に一件) | `aedilis` の `POST /api/checkin/gateway-verify` | 10 秒 |

深さは 2、単位は最大 3。`record` が失敗しても根は `succeeded` で、`data.attendance.status` が `pending` になる。

成功は 200 で、`ok: true, method: "staff_override", attendance:{ status }`。`status` は `recorded` か `pending`。`pending` は、まだ付いていない。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400 | `bad_request` | 項目が無い、理由の語が違う | 直す |
| 429 | `daily_override_limit` | 一日の上限。`retry-after` は付かない | 翌日を待つ |

| 入力・状況 | 期待結果 |
|---|---|
| Aedilis が記録する | 200。`status` は `recorded` |
| Aedilis につながらない | 200。`status` は `pending`、outbox が一件増える |
| 同じ日の 21 回目 (既定の上限) | 429 `daily_override_limit`。送らない |

| 切り替え | 内容 |
|---|---|
| 今の口 | 最長 10 秒待って、一度に返す |
| 今の相手 | 無し |
| 変わること | 送信の結果が後から届く |
| 並べて動かす間 | 相手が無いので、並べない |

### staff.identity.sync

職員が、失効の指示と同意を、定期の同期を待たずに Cernere から取る。

| 項目 | 内容 |
|---|---|
| 口 | `POST /identity/admin/sync` |
| 認証と認可 | 職員。Cernere へは service token (`face-revocation:read`、`face-consent:read`) を使う |
| 副作用 | 失効した人と、有効な同意が 1 件も無い人の顔の登録、写真、同意の写しを消す。同意の写しを更新する。パスキーの公開鍵は同期しない |
| 使う相手 | 公開しているリポに呼び出し元は無い |
| `timeoutMs` | 40000。service token の 8 秒と、失効の指示、同意の 15 秒ずつに 2 秒を足した |

要求の本文は読まない。

```text
identity-sync
├─ revocations                    失効の指示を取り、登録を消す
└─ consents    after revocations  同意を取り、写しを更新する
```

| 単位 | `after` | 必須 | 結果 | 失敗の理由 | 実行する所 | 上限の時間 |
|---|---|---|---|---|---|---|
| `revocations` | - | 任意 | `applied:整数` | `cernere-unavailable` (再試行可)、`cernere-unsupported` (再試行不可。口が無い) | `cernere` の `GET /api/identity/face-revocations` | 23 秒 (service token を含む) |
| `consents` | `revocations` | 任意 | `applied:整数` | 同上 | `cernere` の `GET /api/identity/face-consents` | 15 秒 |

深さは 2、単位は最大 3。どちらかが失敗しても、もう一方は進め、根は `succeeded` とする。取り込みは何度やっても同じ結果になる。

成功は 200 で、`ok: true` と `result`。

| 項目 | 型 | 内容 |
|---|---|---|
| `result.revocations`、`result.consents` | `{ ok:真偽, unsupported:真偽, applied:整数 }` | `ok` は取り込めたか、`unsupported` は Cernere が 404 を返したか |

外側の `ok` は「試した」ことだけを示す。取り込めたかどうかは `result` の中の `ok` で見る。固有の拒否は無い。

| 入力・状況 | 期待結果 |
|---|---|
| Cernere が両方に答える | 200。`result` の `ok` は両方 `true` |
| Cernere につながらない | 200。`result` の `ok` は両方 `false`。前の写しで続ける |
| 失効の指示だけ 404 | 200。`revocations.unsupported` は `true`、`consents` は取り込む |

| 切り替え | 内容 |
|---|---|
| 今の口 | 最長 38 秒待って、一度に返す |
| 今の相手 | 無し。同じ処理を、定期の同期も行う |
| 変わること | 1 秒で `pending` になり、二つの結果が別々に届く |
| 並べて動かす間 | 相手が無いので、並べない |

## 立ち会いの登録

実装: `native/src/routes/enroll_routes.cpp`、`native/src/face/enrollment_session.cpp`、`native/src/cernere/{student_auth,consent_client}.cpp`

職員が生徒に立ち会い、開始、同意、6 枚の撮影、確定の順に進める。登録のセッションは 10 分で、始めた職員だけが使える。
延びず、再起動で消える。次の拒否は、`enrollId` を受ける口に共通で、各節では繰り返さない。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 403 | `enrollment_forbidden` | ほかの職員が始めた登録 | 始めた職員が続ける |
| 410 | `enroll_expired` | 無い、10 分を過ぎた | 始め直す |

### enroll.session.start

職員が、生徒の認証コードで本人を決め、登録を始める。

| 項目 | 内容 |
|---|---|
| 口 | `POST /identity/enroll/start` |
| 認証と認可 | 職員。生徒は、自分で出した一回限りの認証コードで示す。Cernere へは service token (`auth-code:kiosk-exchange`) を使う |
| 副作用 | 認証コードを使い切り、登録のセッションを作る |
| 回数の上限 | 共通 |
| `timeoutMs` | 26000。同意文、service token、交換の 8 秒ずつに 2 秒を足した |

要求は `studentAuthCode:文字列` で、必須。`OSTIARIUS_FACE_CONSENT_SOURCE=local` の検証用の設定では、`local:<利用者 ID>` を受け、Cernere を呼ばない。

```text
enroll-start
├─ fetch-policy                         生徒に見せる同意の版と文面を取る
├─ resolve-student after fetch-policy     認証コードを利用者に換える
└─ open              after resolve-student  登録のセッションを作る
```

| 単位 | `after` | 必須 | 結果 | 失敗の理由 | 実行する所 | 上限の時間 |
|---|---|---|---|---|---|---|
| `fetch-policy` | - | 必須 | なし。根の `data` に入れる | `policy-unavailable` (再試行可。コードは使っていない) | `cernere` の `GET /api/identity/face-consent/policy` | 8 秒 |
| `resolve-student` | `fetch-policy` | 必須 | なし。根の `data` に入れる | `student-auth-failed` (再試行不可。コードは使い切ったかもしれない) | `cernere` の `POST /api/auth/login` と `POST /api/auth/code/exchange` | 16 秒 |
| `open` | `resolve-student` | 必須 | なし。根の `data` に入れる | なし | 自分 | 2 秒 |

深さは 2、単位は最大 4。

成功は 200。

| 項目 | 型 | 内容 |
|---|---|---|
| `enrollId` | 文字列 | 登録のセッション |
| `student` | `{ userId, hint }` | `hint` は `ID / <末尾 2 文字>` |
| `consent` | `{ policyVersion, text }` | 生徒に見せる同意文。Cernere が配る今の版。`OSTIARIUS_FACE_CONSENT_SOURCE=local` のときだけ、この PC の持つ版 |
| `shots` | `{ required }` | 6 |

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 401 | `student_auth_failed` | コードが無い、使用済み、期限切れ、Cernere につながらない | 生徒が出し直す |
| 503 | `consent_policy_unavailable` | 同意の版と文面を取れない。コードは使っていない | 時間を置いて、同じコードで始め直す |

| 入力・状況 | 期待結果 |
|---|---|
| 正しい認証コード | 200。`shots.required` は 6 |
| 使用済みの認証コード | 401 `student_auth_failed` |
| 同意の版と文面を取れない | 503 `consent_policy_unavailable`。認証コードは使わない |
| 職員の資格が無い | 401 `staff_unauthorized`。Cernere を呼ばない |

| 切り替え | 内容 |
|---|---|
| 今の口 | 最長 24 秒待って、一度に返す |
| チェーンの口 | [本文に `ctx` を付ける](screen-chains.md)。C++ 版にだけある |
| 今の相手 | `/kiosk` の画面 (まだ `ctx` を付けない) |
| 変わること | 1 秒で返らなければ `pending`。`enrollId` は後から届く |
| 並べて動かす間 | `ctx` の無い要求には、今までどおり一度に返す |

### enroll.consent.record

生徒の同意を、Cernere と、この PC の写しに記録する。撮り直しの登録でも同じ口を使う。

| 項目 | 内容 |
|---|---|
| 口 | `POST /identity/enroll/consent` |
| 認証と認可 | 職員。Cernere へは、`start` で受け取った生徒本人の access token で記録する |
| 副作用 | Cernere に同意を残し、写しを置き、生徒の token を捨てる |
| `timeoutMs` | 10000。同意の記録の 8 秒に 2 秒を足した |

要求は `enrollId:文字列, accepted:真偽` で、どちらも必須。`accepted` は `true` だけ。

```text
enroll-consent
├─ record                Cernere に、始めたときに示した版の同意を記録する
└─ copy   after record   この PC に写しを置く
```

| 単位 | `after` | 必須 | 結果 | 失敗の理由 | 実行する所 | 上限の時間 |
|---|---|---|---|---|---|---|
| `record` | - | 必須 | `policyVersion:文字列` | `policy-changed` (再試行不可。始め直す)、`consent-refused` (再試行不可)、`cernere-unavailable` (残る副作用は `unknown`)、`enrollment-expired` (登録が無いか切れた。頼んでいない) | `cernere` の `POST /api/identity/face-consent` | 8 秒 |
| `copy` | `record` | 必須 | なし | `enrollment-expired` (この PC には残らない。Cernere の同意は残るので、根の副作用は `partial`) | 自分 | 2 秒 |

深さは 2、単位は最大 3。

成功は 200 で、`ok: true, policyVersion:文字列` (記録した版。始めたときに示した版と同じ)。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 409 | `consent_required` | `enrollId` が無い、`accepted` が `true` でない。職員の資格より先に見る | 同意を確かめる |
| 409 | `consent_policy_changed` | 示した版が、Cernere の今の版でなくなった。登録は取りやめになる | 新しい認証コードで始め直す |
| 503 | `consent_record_failed` | Cernere が受け付けない、つながらない、待つ間に期限が切れた、二度目の記録 | 始め直す |

| 入力・状況 | 期待結果 |
|---|---|
| Cernere が受け付ける | 200。撮影へ進める |
| Cernere が 409 を返す | 409 `consent_policy_changed`。同じ `enrollId` は、その後 410 |
| Cernere が 422 を返す | 503 `consent_record_failed`。ほかの版は試さない |

| 切り替え | 内容 |
|---|---|
| 今の口 | 最長 8 秒待って、一度に返す |
| チェーンの口 | [本文に `ctx` を付ける](screen-chains.md)。C++ 版にだけある |
| 今の相手 | `/kiosk` の画面 (まだ `ctx` を付けない) |
| 変わること | 1 秒で返らなければ `pending`。撮影は、根が `succeeded` になってから始める |
| 並べて動かす間 | `ctx` の無い要求には、今までどおり一度に返す |

### enroll.frame.add

職員が、生徒の顔を一枚撮って足す。

| 項目 | 内容 |
|---|---|
| 口 | `POST /identity/enroll/frame` |
| 認証と認可 | 職員 |
| 副作用 | 特徴だけをメモリに足す。画像は残さない |
| 待つ長さ | 顔の判定の別プロセスを最長 8 秒 |

要求は `multipart/form-data`。

| 項目 | 型 | 必須 | 値域 |
|---|---|---|---|
| `enrollId` | 文字列 | 必須 | |
| `frame` | ファイル | 必須 | 200,000 バイトまで |

ほかの項目は読まない。成功は 200 で、`accepted:真偽, hint:文字列, shotsDone:整数, shotsRequired:整数`。`hint` は `accepted` か `hold_still`。
同意の前の一枚、顔を取り出せない一枚は `accepted: false` で、数に入らない。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400 | `bad_request` | 項目が無い、画像が大きい | 直す |

別プロセスが止まっている、忙しい、画像を読めないときは 500 になる。

| 入力・状況 | 期待結果 |
|---|---|
| 同意の後に、正面の顔 | 200。`accepted` は `true`、`shotsDone` が一つ増える |
| 同意の前 | 200。`accepted` は `false` |

### enroll.photo.add

職員が、生徒の写真を一枚受け取り、審査待ちの登録を作る。

| 項目 | 内容 |
|---|---|
| 口 | `POST /identity/enroll/photo` |
| 認証と認可 | 職員 |
| 副作用 | 写真と審査待ちの特徴を、封をして保存する。監査に残す。承認まで照合に使わない |
| 待つ長さ | 顔の判定の別プロセスを最長 8 秒 |

要求は `multipart/form-data`。

| 項目 | 型 | 必須 | 値域 |
|---|---|---|---|
| `enrollId` | 文字列 | 必須 | |
| `photo` | ファイル | 必須 | `image/jpeg`、`image/png`、`image/webp`。2,000,000 バイトまで。別プロセスが受ける大きさは 200,000 バイトまで |

成功は 200 で、`ok: true, state: "pending", version:整数`。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400 | `bad_request` | 項目が無い | 直す |
| 409 | `consent_required` | 同意の前 | 同意を記録する |
| 415 | `unsupported_photo` | 種類か大きさが合わない | 直す |
| 422 | `no_face_in_photo` | 顔を取り出せない。何も保存しない | 別の写真を使う |

別プロセスが断ったとき (200,000 バイトを超える写真を含む) は 500 になる。

| 入力・状況 | 期待結果 |
|---|---|
| 顔の写った写真 | 200。審査の一覧に出る |
| 顔の無い写真 | 422 `no_face_in_photo`。写真も残らない |

### enroll.template.commit

職員が、撮った 6 枚から登録を確定する。

| 項目 | 内容 |
|---|---|
| 口 | `POST /identity/enroll/commit` |
| 認証と認可 | 職員 |
| 副作用 | 平均した特徴を、照合に使う形で保存し、監査に残し、登録のセッションを終える。前の登録は置き換える |

要求は `enrollId:文字列` で、必須。成功は 200 で、`ok: true, version:整数`。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400 | `bad_request` | `enrollId` が無い | 直す |
| 409 | `consent_required` | 同意の前 | 同意を記録する |
| 409 | `insufficient_shots` | 6 枚に足りない | 撮り足す |

| 入力・状況 | 期待結果 |
|---|---|
| 6 枚を撮った後 | 200。すぐ照合に使われる |
| 5 枚 | 409 `insufficient_shots`。セッションは残る |

### enroll.session.cancel

職員が、登録を途中でやめる。

| 項目 | 内容 |
|---|---|
| 口 | `DELETE /identity/enroll/:enrollId` |
| 認証と認可 | 職員 |
| 副作用 | 撮った特徴と、生徒の token をメモリから消す。Cernere に記録した同意は消さない |

要求は path の `enrollId`。成功は 200 で、`ok: true`。拒否は共通の 403 と 410 だけ。

| 入力・状況 | 期待結果 |
|---|---|
| 進行中の登録 | 200。以後その `enrollId` は 410 |
| ほかの職員の登録 | 403 `enrollment_forbidden` |

### enroll.registration.delete

職員の立ち会いで、本人の顔の登録を消す。

| 項目 | 内容 |
|---|---|
| 口 | `DELETE /identity/enroll/registration/:userId` |
| 認証と認可 | 職員 |
| 副作用 | 特徴、写真、同意の写しをすぐ消し、監査に残す。Cernere への同意の撤回は outbox に積み、後で送る |
| 使う相手 | 公開しているリポに呼び出し元は無い |

要求は path の `userId`。成功は 200 で、`ok: true, removed:{ templates, photos, consents }` (消した件数)。Cernere に撤回が届いたことは示さない。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 404 | `registration_not_found` | 消すものが無い | 不要 |

| 入力・状況 | 期待結果 |
|---|---|
| 登録のある人 | 200。outbox が一件増える |
| 二度目 | 404。outbox は増えない |

## 写真の審査

実装: `native/src/routes/review_routes.cpp`、`native/src/face/review.cpp`

写真から作った登録を、職員が目の前の本人と比べて認める。撮り直しは、[立ち会いの登録](#立ち会いの登録)の
`enroll.consent.record` と `enroll.frame.add` を同じ `enrollId` で使う。承認と却下は、この PC のデータベースだけで終わる。

### review.candidates.list

職員が、審査待ちの人と、まだ登録の無い人を見る。

| 項目 | 内容 |
|---|---|
| 口 | `GET /identity/review/candidates` |
| 認証と認可 | 職員。Cernere へは service token (`identity-roster:read`) を使う |
| 副作用 | なし |
| `timeoutMs` | 18000。service token の 8 秒と、名簿の 8 秒に 2 秒を足した |
| `durable` | `false`。副作用が無いので、やり直せる |

要求は無い。

```text
review-candidates
├─ pending    審査待ちの人を読む
└─ roster     Cernere の名簿から、登録の無い人を足す
```

| 単位 | `after` | 必須 | 結果 | 失敗の理由 | 実行する所 | 上限の時間 |
|---|---|---|---|---|---|---|
| `pending` | - | 必須 | `candidates` の審査待ちの分 | なし | 自分 | 2 秒 |
| `roster` | - | 任意 | `candidates` の未登録の分 | `cernere-unavailable` (再試行可) | `cernere` の `GET /api/identity/roster` | 16 秒 (service token を含む) |

深さは 2、単位は最大 3。`pending` の結果は、`roster` を待たずに表示してよい。

成功は 200。

| 項目 | 型 | 内容 |
|---|---|---|
| `candidates` | `{ userId, hint, state, hasPhoto }[]` | `state` は `pending` か `unregistered`。職員の役割の人は出さない。未登録の人は、全体で 200 件になるまで足す |
| `rosterAvailable` | 真偽 | 名簿を引けたか。偽なら未登録の人は出ない |

固有の拒否は無い。

| 入力・状況 | 期待結果 |
|---|---|
| Cernere が答える | 200。審査待ちが先、未登録が後 |
| Cernere につながらない | 200。`rosterAvailable` は `false`、審査待ちだけ |

| 切り替え | 内容 |
|---|---|
| 今の口 | 審査待ちが分かっていても、名簿を最長 16 秒待ってから一度に返す |
| 今の相手 | `/kiosk` の画面 |
| 変わること | 審査待ちがすぐ見え、未登録の人は後から足される |
| 並べて動かす間 | 画面を同時に替えられるので、並べない |

### review.reenroll.start

職員が、写真の代わりに撮り直して承認するための登録を始める。

| 項目 | 内容 |
|---|---|
| 口 | `POST /identity/review/reenroll/start` |
| 認証と認可 | 職員。生徒は一回限りの認証コードで示す |
| 副作用 | [`enroll.session.start`](#enrollsessionstart) と同じ |
| `timeoutMs` | 26000。`enroll.session.start` と同じ |

要求は `userId:文字列, studentAuthCode:文字列` で、どちらも必須。チェーンの形と切り替えは `enroll.session.start` と同じで、
根の名前は `reenroll-start` とする。認証コードが別の人のものなら、`resolve-student` が `student-mismatch` (再試行不可。残る副作用は `committed`) で失敗する。成功は 200 で、
`enrollId, consent, shots` (同じ形。`student` は無い)。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400 | `bad_request` | `userId` が無い、空 | 直す |
| 401 | `student_auth_failed` | `enroll.session.start` と同じ | 生徒が出し直す |
| 409 | `student_mismatch` | 認証コードが別の人のもの。コードは使い切る | 本人が出し直す |
| 503 | `consent_policy_unavailable` | `enroll.session.start` と同じ | 時間を置いて始め直す |

| 入力・状況 | 期待結果 |
|---|---|
| 本人の認証コード | 200 |
| 別の人の認証コード | 409 `student_mismatch`。登録を始めない |

### review.application.approve

職員が、審査待ちの登録を認める。

| 項目 | 内容 |
|---|---|
| 口 | `POST /identity/review/approve` |
| 認証と認可 | 職員 |
| 副作用 | 照合に使う登録にし、監査に残す。外へは出ない |

| 項目 | 型 | 必須 | 値域 |
|---|---|---|---|
| `userId` | 文字列 | 必須 | |
| `mode` | 文字列 | 任意 | `reenroll` (撮り直した 6 枚を使う。既定) か `promote-photo` (写真の特徴をそのまま使う) |
| `enrollId` | 文字列 | `reenroll` なら必須 | `review.reenroll.start` の値 |

成功は 200 で、`ok: true, mode:文字列`。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400 | `bad_request` | `userId` が無い、`mode` の語が違う | 直す |
| 404 | `pending_not_found` | `promote-photo` で、審査待ちが無い | 一覧を読み直す |
| 409 | `enrollment_required` | `reenroll` で、登録が無い、切れた、別の人、同意の前 | 撮り直しを始める |
| 409 | `insufficient_shots` | 6 枚に足りない | 撮り足す |

| 入力・状況 | 期待結果 |
|---|---|
| `mode` を省き、6 枚を撮った `enrollId` | 200。`mode` は `reenroll` |
| `promote-photo` で、審査待ちの人 | 200。照合に使われる |
| `reenroll` で `enrollId` が無い | 409 `enrollment_required` |

### review.application.reject

職員が、審査待ちの登録を断る。

| 項目 | 内容 |
|---|---|
| 口 | `POST /identity/review/reject` |
| 認証と認可 | 職員 |
| 副作用 | その人の特徴、写真、同意の写しを消し、理由を監査に残す。審査待ちかどうかは区別しないので、認めた後の登録も消える。Cernere へは何も送らない |

要求は `userId:文字列, reason:文字列` で、どちらも必須。`reason` は前後の空白を除いて 1〜256 文字。成功は 200 で、`ok: true`。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400 | `bad_request` | `userId` が無い | 直す |
| 400 | `reason_required`、`reason_too_long` | 理由が無い、長い。何も消さない | 直す |
| 404 | `pending_not_found` | 特徴も写真も無い | 一覧を読み直す |

| 入力・状況 | 期待結果 |
|---|---|
| 理由を付けて断る | 200。写真と特徴が消える |
| 理由が空白だけ | 400 `reason_required`。何も消えない |
