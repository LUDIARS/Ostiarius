---
title: 受付端末の API
type: interface
service: ostiarius
domain: kiosk-proximity
status: implemented
---

# 受付端末の API

施設に置いた受付端末の画面と、そこで行う本人確認の口。共通の拒否、受付端末の資格、本文の上限、チェーンに共通の値は
[README](README.md#共通の決まり) に置く。出席の証明と送信の結果の形は [checkin.md](checkin.md#出席の証明と送信) にある。

## 画面

実装: `native/src/routes/kiosk_routes.cpp`、`native/src/kiosk/authorization.cpp`

### kiosk.page.show

受付端末のブラウザが画面を開く。

| 項目 | 内容 |
|---|---|
| 口 | `GET /kiosk` |
| 認証と認可 | 受付端末 |
| 副作用 | `x-ostiarius-kiosk` があれば、1 時間の cookie を作って返す |
| 使う相手 | `browser` |

要求は、見出しの `x-ostiarius-kiosk:文字列` (任意)。成功は 200 の HTML。cookie は `ostiarius_kiosk_session` で、
`HttpOnly`、`SameSite=Strict`、`Path=/kiosk`、TLS なら `Secure`。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 403 | `secure_transport_required` | 平文の LAN から共有 token を送った | TLS で開く |

| 入力・状況 | 期待結果 |
|---|---|
| 同じ PC のブラウザで平文の `localhost` を開く | 200。token は要らない |
| 別の端末から TLS で、正しい token を付けて開く | 200 と cookie |
| 平文の LAN から token を付けて開く | 403。cookie を作らない |

### kiosk.passkey-qr.show

来場者の端末でパスキーの画面を開くための QR を返す。

| 項目 | 内容 |
|---|---|
| 口 | `GET /kiosk/passkey-qr/:sessionId` |
| 認証と認可 | 受付端末 |
| 副作用 | なし。セッションの期限も延ばさない |
| 使う相手 | `browser` (`/kiosk`) |

要求は path の `sessionId` ([`identity.session.create`](#identitysessioncreate) の値)。成功は 200 の `image/svg+xml` で、中身は
`<OSTIARIUS_PWA_ORIGIN>/checkin?nonce=<sessionId>`。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 410 | `session_expired` | セッションが無い、切れた | 作り直す |

| 入力・状況 | 期待結果 |
|---|---|
| 有効なセッション | 200 の SVG |
| 作ってから 60 秒触れていない | 410 `session_expired` |

## 本人確認のセッション

実装: `native/src/routes/passkey_routes.cpp`、`native/src/kiosk/identity_sessions.cpp`

受付端末の一回の本人確認を表す。メモリだけに持ち、60 秒で切れ、操作のたびに 60 秒延びる。状態を読むだけでは延びない。
この節の口は、`/identity/…` と `/kiosk/identity/…` の両方で同じに動く。cookie は `/kiosk` の下にだけ送られるので、
cookie を使う画面は `/kiosk/identity/…` を呼ぶ。

| `state` | 意味 |
|---|---|
| `idle` | 作っただけ |
| `scanning` | 顔を探している |
| `challenging` | 動作の指示を出した |
| `issued` | 本人を確かめた。以後は使えない |
| `fallback` | 顔では決められなかった。以後、顔には使えない |

### identity.session.create

受付端末が、本人確認を始める。

| 項目 | 内容 |
|---|---|
| 口 | `POST /identity/session`、`POST /kiosk/identity/session` |
| 認証と認可 | 受付端末。nonce が要る |
| 副作用 | セッションを一つ作る |
| 使う相手 | `browser` (`/kiosk`) |
| 回数の上限 | 共通 |

要求は `purpose:文字列` で、必須、`verify` か `enroll`。どちらでも動きは同じ。成功は 200 で、`sessionId:文字列, expiresAt:整数` (epoch ms)。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400 | `bad_request` | `purpose` が違う | 直す |

| 入力・状況 | 期待結果 |
|---|---|
| nonce と `{"purpose":"verify"}` | 200。`expiresAt` は 60 秒後 |
| 同じ nonce の二度目 | 409 `nonce_rejected` |

### identity.session.read

受付端末が、来場者の端末で終わったかどうかを、1 秒ごとに確かめる。

| 項目 | 内容 |
|---|---|
| 口 | `GET /identity/session/:id`、`GET /kiosk/identity/session/:id` |
| 認証と認可 | 受付端末 |
| 副作用 | なし |
| 使う相手 | `browser` (`/kiosk`) |

要求は path の `id`。成功は 200 で、`state:文字列, method?:文字列`。`method` は確かめ方が決まってから付き、`passkey`、`face`、
`face_passive` のどれか。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 410 | `session_expired` | 無い、切れた | 作り直す |

| 入力・状況 | 期待結果 |
|---|---|
| 作った直後 | 200。`state` は `idle`、`method` は無い |
| パスキーで確かめた後 | 200。`state` は `issued`、`method` は `passkey` |

## パスキー

実装: `native/src/routes/passkey_routes.cpp`、`native/src/checkin/passkey_checkin.cpp`

[`checkin.passkey.begin`](checkin.md#checkinpasskeybegin) と [`checkin.passkey.finish`](checkin.md#checkinpasskeyfinish) に、本人確認の
セッションとの結び付けを足したもの。要求、応答、拒否、チェーンの形は、書いた差のほかは同じとする。
来場者の端末が呼ぶので、受付端末の資格を求めない。

### identity.passkey.begin

来場者の端末が、受付端末のセッションに結び付けたパスキーの要求を受け取る。

| 項目 | 内容 |
|---|---|
| 口 | `POST /identity/passkey/begin`、`POST /kiosk/identity/passkey/begin` |
| 認証と認可 | なし |
| 副作用 | challenge を一つ覚える。セッションの期限を延ばす |
| 使う相手 | `browser` を想定する。公開しているリポに呼び出し元は無い |
| 回数の上限 | 共通 |

要求は `sessionId:文字列` (任意)。省くとセッションに結び付けない。成功の応答は `checkin.passkey.begin` と同じ。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400 | `bad_request` | `sessionId` が文字列でない、空 | 直す |
| 409 | `no_credentials` | 公開鍵の写しが無い | 同期を待つ |
| 410 | `session_expired` | 指定したセッションが無い、切れた | QR を読み直す |

| 入力・状況 | 期待結果 |
|---|---|
| 有効な `sessionId` | 200 |
| 切れた `sessionId` | 410。セッション無しとして続けない |

### identity.passkey.finish

来場者の端末が署名を返し、出席を記録し、受付端末のセッションを終える。

| 項目 | 内容 |
|---|---|
| 口 | `POST /identity/passkey/finish`、`POST /kiosk/identity/passkey/finish` |
| 認証と認可 | WebAuthn の署名 |
| 副作用 | `checkin.passkey.finish` と同じ。記録できたら、結び付いたセッションを `issued` にする |
| 使う相手 | `browser` を想定する。公開しているリポに呼び出し元は無い |
| 回数の上限 | 共通 |
| `timeoutMs` | 12000。`checkin.passkey.finish` と同じ |

要求、チェーンの形、応答、拒否、切り替えは [`checkin.passkey.finish`](checkin.md#checkinpasskeyfinish) と同じ。

| 入力・状況 | 期待結果 |
|---|---|
| セッションに結び付けた署名で、Aedilis が記録する | 200。セッションは `issued` |
| Aedilis が記録しない | 502。セッションは `issued` にならない |

### identity.passkey.register-hint

受付端末が、パスキーの登録画面を開く QR を出す。

| 項目 | 内容 |
|---|---|
| 口 | `GET /identity/passkey/register-hint`、`GET /kiosk/identity/passkey/register-hint` |
| 認証と認可 | 受付端末 |
| 副作用 | なし。Cernere も呼ばない |
| 使う相手 | `browser` (`/kiosk`) |

要求は無い。成功は 200 で、`registerUrl:文字列` (`<CERNERE_FRONTEND_URL>/profile#passkey`) と `qrSvg:文字列`。固有の拒否は無い。

| 入力・状況 | 期待結果 |
|---|---|
| 受付端末から呼ぶ | 200 |
| 平文の LAN から呼ぶ | 401 `kiosk_unauthorized` |

## 顔

実装: `native/src/routes/face_routes.cpp`、`native/src/face/{verification_flow,sidecar_client}.cpp`

判定の段階と、しきい値は [顔認証](../feature/face-verification.md)、別プロセスの口は [face-sidecar.md](face-sidecar.md) にある。

### identity.face.frame

受付端末が、カメラの一枚を送り、判定の進み具合を受け取る。

| 項目 | 内容 |
|---|---|
| 口 | `POST /identity/face/frame`、`POST /kiosk/identity/face/frame` |
| 認証と認可 | 受付端末。機微な経路 |
| 副作用 | セッションを進め、期限を延ばす。本人が決まった一枚だけ、監査の記録を書いて Aedilis へ出席を送る。確かめられなければ outbox に積む |
| 使う相手 | `browser` (`/kiosk`) |
| 待つ長さ | 判定に最長 120 秒。本人が決まった一枚は、Aedilis の 10 秒が加わる |

要求は `multipart/form-data`。

| 項目 | 型 | 必須 | 値域 |
|---|---|---|---|
| `sessionId` | 文字列 | 必須 | `identity.session.create` の値 |
| `frame` | ファイル | 必須 | 200,000 バイトまで |

成功は 200。

| 項目 | 型 | 内容 |
|---|---|---|
| `state` | 文字列 | `scanning`、`challenging`、`issued`、`fallback` |
| `hint` | 文字列か null | `no_face`、`hold_still`、`spoof_retry`、`no_match`、`ambiguous`、`challenge_failed`、または別プロセスが返した品質の理由 (`too_small`、`blur`、`yaw`、`pitch`) |
| `challenge` | `{ kind, deadline }` か null | `kind` は `blink`、`turn_left`、`turn_right`、`nod`。`deadline` は 8 秒後の epoch ms |
| `result` | `{ subjectHint, assurance }` か null | `issued` のときだけ。利用者 ID は末尾 2 文字だけを出す |
| `attendance` | `{ status }` | `issued` のときだけ。`recorded` か `pending`。`pending` は出席が付いたことを意味しない |

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400 | `bad_request` | 項目が無い、画像が大きい | 直す |
| 409 | `face_disabled` | 別プロセスが止まっている、忙しい、画像を読めない | 一枚送り直す。続くならパスキーか職員へ |
| 410 | `session_expired` | セッションが無い、切れた、`issued` か `fallback` になった | 作り直す |

| 入力・状況 | 期待結果 |
|---|---|
| 顔が写っていない | 200。`state` は `scanning`、`hint` は `no_face` |
| 同じ人と 3 枚続けて一致 (動作の指示を求める設定) | 200。`state` は `challenging` |
| 本人が決まり、Aedilis につながらない | 200。`state` は `issued`、`attendance.status` は `pending` |

## スマホの近接

実装: `native/src/routes/kiosk_routes.cpp`

受付端末のブラウザが、近くのスマホのパスキーで確かめる。背景は [近接のログイン](../feature/kiosk-proximity-login.md)にある。
どの口も機微な経路で、受付端末の資格が要る。`POST` は、`Origin` が `OSTIARIUS_PWA_ORIGIN` と同じで、`content-type` が
`application/json` でなければ 403 `origin_required` とする。challenge は、この口だけのもので 60 秒で切れる。

### kiosk.proximity.capabilities

受付端末が、近接のパスキーを使える設定かを確かめる。

| 項目 | 内容 |
|---|---|
| 口 | `GET /kiosk/proximity/capabilities` |
| 認証と認可 | 受付端末。機微な経路 |
| 副作用 | なし |
| 使う相手 | `browser` (`/kiosk`) |

要求は無い。成功は 200 で、`passkey:真偽, felica:真偽`。`passkey` は、開いている画面の origin が `OSTIARIUS_PWA_ORIGIN` と同じで、
TLS か `localhost` で、名前が RP ID に合うとき真になる。`felica` はいつも偽。

| 入力・状況 | 期待結果 |
|---|---|
| `localhost` で開き、`OSTIARIUS_PWA_ORIGIN` が別の名前 | 200。`passkey` は偽 |
| 設定した origin で開く | 200。`passkey` は真 |

### kiosk.proximity.begin

受付端末が、スマホのパスキーの要求を受け取る。

| 項目 | 内容 |
|---|---|
| 口 | `POST /kiosk/proximity/:sessionId/begin` |
| 認証と認可 | 受付端末。機微な経路 |
| 副作用 | challenge を一つ覚え、セッションに結び付ける |
| 使う相手 | `browser` (`/kiosk`) |
| 回数の上限 | 共通 |

要求は path の `sessionId`。本文は読まない。成功の応答は [`checkin.passkey.begin`](checkin.md#checkinpasskeybegin) と同じ形で、
`transports` は `["hybrid"]`、加えて `hints: ["hybrid"]` が付く。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 403 | `origin_required` | `Origin` か `content-type` が違う | `/kiosk` の画面から使う |
| 404 | `unknown_action` | `begin` と `finish` のほか | 直す |
| 409 | `origin_not_supported` | `capabilities` の `passkey` が偽 | 設定した origin で開く |
| 409 | `session_busy` | 同じセッションの処理中 | 終わるのを待つ |
| 409 | `no_credentials` | 公開鍵の写しが無い | 同期を待つ |
| 410 | `session_closed` | セッションが無い、切れた、`issued` になった | 作り直す |

| 入力・状況 | 期待結果 |
|---|---|
| 有効なセッション | 200。`hints` は `["hybrid"]` |
| 終わったセッション | 410 `session_closed` |

### kiosk.proximity.finish

受付端末がスマホの署名を送り、出席を記録する。

| 項目 | 内容 |
|---|---|
| 口 | `POST /kiosk/proximity/:sessionId/finish` |
| 認証と認可 | 受付端末と WebAuthn の署名。機微な経路 |
| 副作用 | `identity.passkey.finish` と同じ |
| 使う相手 | `browser` (`/kiosk`)。画面は 15 秒で待つのをやめる |
| 回数の上限 | 共通 |
| `timeoutMs` | 12000 |

要求、チェーンの形、応答、切り替えは [`checkin.passkey.finish`](checkin.md#checkinpasskeyfinish) と同じ。拒否は `begin` の表
(`no_credentials` を除く) と `checkin.passkey.finish` の表に、次を足す。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400 | `challenge_mismatch` | ほかのセッションの challenge | begin からやり直す |

| 入力・状況 | 期待結果 |
|---|---|
| 同じセッションの署名で、Aedilis が記録する | 200。セッションは `issued` |
| ほかのセッションで作った署名 | 400 `challenge_mismatch`。challenge は使い切る |
| 確かめている間にもう一度送る | 409 `session_busy` |

## 現地確認 MFA

実装: `native/src/routes/onsite_mfa_routes.cpp`、`native/src/onsite_mfa/{completion,session_store}.cpp`、`native/src/cernere/attestation_submit.cpp`

Cernere の MFA を、受付端末の前での本人確認で通す。流れと決定は [現地確認 MFA](../feature/onsite-mfa-factor.md)、始める口は
[`mfa.onsite.open`](lan-api.md#mfaonsiteopen) にある。出席は記録しない。同時に有効なセッションは一つだけとする。

送信の結果は `mfa` に、次の形で入る。

| 項目 | 型 | 内容 |
|---|---|---|
| `state` | 文字列 | `waiting`、`submitted`、`rejected`、`expired`。送信中は `waiting` |
| `error` | 文字列 | `rejected` のときだけ |

`error` は、Cernere の語 (`invalid_format`、`unknown_kiosk`、`revoked_kiosk`、`invalid_signature`、`purpose_mismatch`、
`nonce_unknown`、`nonce_used`、`subject_mismatch`、`stale`、`assurance_insufficient`、`place_not_allowed`、
`mfa_revision_changed`) か、送る側の語 (`purpose_not_allowed`、`service_token_unavailable`、`cernere_unreachable`、
`submit_unauthorized`、`submit_failed`) のどれか。`rejected` は終わりで、ログイン画面からやり直す。

### kiosk.mfa.current

受付端末が、確認待ちがあるかを 2 秒ごとに見る。

| 項目 | 内容 |
|---|---|
| 口 | `GET /kiosk/mfa/current` |
| 認証と認可 | 受付端末 |
| 副作用 | なし |
| 使う相手 | `browser` (`/kiosk`) |

要求は無い。成功は 200 で、`session:{ sessionId, expiresAt } か null`。nonce は返さない。固有の拒否は無い。

| 入力・状況 | 期待結果 |
|---|---|
| 確認待ちがある | 200。`session` に ID と期限 |
| 無い、または期限切れ | 200。`session` は null |

### kiosk.mfa.face-frame

受付端末が、カメラの一枚で MFA の本人を確かめる。

| 項目 | 内容 |
|---|---|
| 口 | `POST /kiosk/mfa/:sessionId/face/frame` |
| 認証と認可 | 受付端末。機微な経路 |
| 副作用 | [`identity.face.frame`](#identityfaceframe) と同じ。本人が決まった一枚で、出席の代わりに MFA の証明を Cernere へ一回送る |
| 使う相手 | `browser` (`/kiosk`) |
| 待つ長さ | 判定に最長 120 秒。本人が決まった一枚は、service token の 120 秒と送信の 10 秒が加わる |

要求は `multipart/form-data` で、`identitySessionId` ([`identity.session.create`](#identitysessioncreate) の値) と `frame` が必須。
`frame` の値域は `identity.face.frame` と同じ。成功は 200 で、`identity.face.frame` の応答から `attendance` を除き、`issued` のときだけ
`mfa` を足す。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400 | `bad_request` | 項目が無い、画像が大きい | 直す |
| 409 | `mfa_session_closed` | MFA のセッションが `waiting` でない。`mfa` に今の状態か null | ログイン画面からやり直す |
| 409 | `face_disabled` | 別プロセスを使えない | パスキーを使う |
| 410 | `session_expired` | 本人確認のセッションが無い、終わった | 作り直す |

| 入力・状況 | 期待結果 |
|---|---|
| 本人が決まり、Cernere が受け取る | 200。`mfa.state` は `submitted` |
| 受付端末の前の人が、ログイン中の人と違う | 200。`mfa` は `rejected`、`error` は `subject_mismatch` |

### kiosk.mfa.passkey-begin

受付端末が、MFA のためのパスキーの要求を受け取る。

| 項目 | 内容 |
|---|---|
| 口 | `POST /kiosk/mfa/:sessionId/passkey/begin` |
| 認証と認可 | 受付端末 |
| 副作用 | challenge を一つ覚え、MFA のセッションに結び付ける |
| 使う相手 | `browser` (`/kiosk`) |
| 回数の上限 | 共通 |

要求は path の `sessionId`。成功の応答は [`checkin.passkey.begin`](checkin.md#checkinpasskeybegin) と同じ。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 409 | `mfa_session_closed` | `waiting` でない | ログイン画面からやり直す |
| 409 | `no_credentials` | 公開鍵の写しが無い | 同期を待つ |

| 入力・状況 | 期待結果 |
|---|---|
| 待っているセッション | 200 |
| 期限切れのセッション | 409。`mfa.state` は `expired` |

### kiosk.mfa.passkey-finish

受付端末が署名を送り、MFA の証明を Cernere へ届ける。

| 項目 | 内容 |
|---|---|
| 口 | `POST /kiosk/mfa/:sessionId/passkey/finish` |
| 認証と認可 | 受付端末と WebAuthn の署名。Cernere へは service token (`onsite-mfa:submit`) で送る |
| 副作用 | challenge を使い切り、証明を Cernere へ一回送る。失敗しても送り直さない |
| 使う相手 | `browser` (`/kiosk`) |
| 回数の上限 | 共通 |
| `timeoutMs` | 132000。service token の 120 秒と、送信の 10 秒に 2 秒を足した |

要求は `response:object` で、必須。[`checkin.passkey.finish`](checkin.md#checkinpasskeyfinish) と同じ。

```text
mfa-passkey-finish
├─ verify                 署名を確かめ、セッションを確保し、証明に署名する
└─ submit   after verify  Cernere が MFA を受け付ける
```

| 単位 | `after` | 必須 | 結果 | 失敗の理由 | 実行する所 | 上限の時間 |
|---|---|---|---|---|---|---|
| `verify` | - | 必須 | なし。利用者 ID は出さない | 下の拒否。受付の前に拒む | 自分 | 2 秒 |
| `submit` | `verify` | 必須 | なし。受け付けたかどうかだけ | `mfa-rejected` (再試行不可)、`cernere-unreachable` (残る副作用は `unknown`)、`service-token-unavailable`。どれもセッションは終わる | `cernere` の `POST /api/auth/login` と `POST /api/mfa/onsite/attestations` | 130 秒 |

深さは 2、単位は最大 3。

成功は 200 で、`mfa`。Cernere が拒んだときも 200 で、`mfa.state` が `rejected` になる。チェーンでは、拒まれたら根を `failed` とし、
`mfa.error` の語を `data` に入れる。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400、401 | `checkin.passkey.finish` と同じ | 署名の誤り | begin からやり直す |
| 400 | `challenge_mismatch` | ほかのセッションの challenge | begin からやり直す |
| 409 | `mfa_session_closed` | もう送った、期限切れ | ログイン画面からやり直す |

| 入力・状況 | 期待結果 |
|---|---|
| 正しい署名で、Cernere が受け取る | 200。`mfa.state` は `submitted` |
| Cernere につながらない | 200。`mfa` は `rejected`、`error` は `cernere_unreachable` |
| 同じ MFA のセッションの二度目 | 409 `mfa_session_closed`。送信は一回だけ |

| 切り替え | 内容 |
|---|---|
| 今の口 | 最長 130 秒待って、一度に返す |
| 今の相手 | `/kiosk` の画面。ログイン中の端末は、結果を Cernere から受け取る |
| 変わること | 1 秒で「確かめた。送信中」が分かる |
| 並べて動かす間 | 画面を同時に替えられるので、並べない |
