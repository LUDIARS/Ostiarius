---
title: LAN の API
type: interface
service: ostiarius
domain: lan-http-security
status: implemented
---

# LAN の API

`/api/` の下の口と、公開鍵の口。共通の拒否、許す `Origin`、チェーンに共通の値は [README](README.md#共通の決まり) に置く。

## 状態と公開鍵

実装: `native/src/server/service.cpp`、`native/src/attestation/location_statement.cpp`

どれも認証を求めない。会場の LAN の外へ出さないことを前提とする。

### service.health.read

監視と会場の案内が、動いているか、何を使えるかを見る。

| 項目 | 内容 |
|---|---|
| 口 | `GET /api/health` |
| 認証と認可 | なし |
| 副作用 | なし |
| 使う相手 | `excubitor` (`excubitor.catalog.yaml` の `health`)、`glab` ([位置の宣言](../feature/gps-location-statement.md)を受け取る) |
| 待つ長さ | 顔の判定の別プロセスの `/v1/health` を最長 120 秒。つながらなければすぐ `sidecar.ok: false` |

要求は無い。成功は 200。

| 項目 | 型 | 内容 |
|---|---|---|
| `ok`、`service`、`version` | 真偽、文字列、文字列 | `true`、`ostiarius`、版 |
| `lanUrl` | 文字列か null | 会場の端末から開ける URL。決められなければ null |
| `lanId`、`facilityId` | 文字列 | 会場のゲートウェイと施設の ID |
| `credentials` | 整数 | パスキーの公開鍵の写しの数 |
| `faceTemplates`、`facePending` | 整数 | 使える顔の登録と、審査待ちの数 |
| `sidecar` | `{ ok, modelId }` | 顔の判定の別プロセス |
| `outbox` | 整数 | まだ届いていない出席と撤回の数 |
| `methods` | 文字列の配列 | `passkey`。TLS なら、開いている `session` と `password` も入る |
| `lanTransport` | 文字列 | `http` か `https` |
| `startupLanDns` | 文字列 | 起動時の LAN DNS の更新。`off`、`created`、`updated`、`unchanged` |
| `secureContextMethods` | 文字列の配列 | `passkey`、`camera` |
| `locationStatement` | 文字列 | 署名した位置の宣言。設定の無い会場では項目ごと省く |

`ok` は、このプロセスが答えられることだけを示す。Cernere、Aedilis、別プロセスの具合は含まない。固有の拒否は無い。

| 入力・状況 | 期待結果 |
|---|---|
| 別プロセスが動いていない | 200。`ok` は `true`、`sidecar.ok` は `false` |
| 位置を設定していない | 200。`locationStatement` の項目が無い |

### service.location.read

署名した会場の位置だけを返す。

| 項目 | 内容 |
|---|---|
| 口 | `GET /api/location` |
| 認証と認可 | なし |
| 副作用 | なし。呼ぶたびに新しく署名する |
| 使う相手 | 公開しているリポに呼び出し元は無い |

要求は無い。成功は 200 で、`locationStatement:文字列`。形と有効な時間は [位置の宣言](../feature/gps-location-statement.md)にある。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 404 | `location_not_configured` | 位置の 3 つの設定が揃わない | 設定する |

| 入力・状況 | 期待結果 |
|---|---|
| 位置を設定した会場 | 200。`/api/health` と同じ形の宣言 |
| 設定が欠けた会場 | 404 `location_not_configured` |

### service.public-key.read

運用者が、証明を確かめる公開鍵を Cernere と Aedilis に登録するために読む。

| 項目 | 内容 |
|---|---|
| 口 | `GET /gateway-public-key` |
| 認証と認可 | なし。秘密は含まない |
| 副作用 | なし |
| 使う相手 | 運用者 (Cernere の受付端末の管理画面に貼る) |

要求は無い。成功は 200 で、`lanId:文字列, facilityId:文字列, publicKeyPem:文字列` (Ed25519、SPKI PEM)。固有の拒否は無い。

| 入力・状況 | 期待結果 |
|---|---|
| 呼ぶ | 200。`publicKeyPem` は公開鍵だけ |

## 一回限りの nonce

実装: `native/src/server/app.cpp`、`native/src/http_security/nonce.cpp`

### lan.nonce.issue

画面が、始める口に付ける nonce を受け取る。

| 項目 | 内容 |
|---|---|
| 口 | `POST /api/lan/nonce` |
| 認証と認可 | なし。本人の確認にはならない |
| 副作用 | nonce を一つ覚える。3 分、メモリだけ |
| 使う相手 | `browser` (`/kiosk`、`/mobile-checkin`) |
| 回数の上限 | 共通 |

要求の本文は読まない。成功は 200 で、`nonce:文字列` (32 バイトの base64url)、`expiresAt:整数` (epoch ms)。
次の要求の `x-ostiarius-nonce` に入れる。受け取った時点で使い切り、その後の処理が失敗しても戻らない。固有の拒否は無い。

| 入力・状況 | 期待結果 |
|---|---|
| 発行した値を一回使う | 通る |
| 同じ値を二回使う | 二回目は 409 `nonce_rejected` |
| 60 秒で 31 回目 (loopback 以外) | 429 `rate_limited` |

## 現地確認 MFA の受け口

実装: `native/src/routes/onsite_mfa_routes.cpp`、`native/src/onsite_mfa/session_store.cpp`

ログイン中の端末が、施設の LAN で受付端末へ確認を頼む。流れは [現地確認 MFA](../feature/onsite-mfa-factor.md)、受付端末の側の口は
[kiosk.md](kiosk.md#現地確認-mfa) にある。平文の LAN からでも受ける。

### mfa.onsite.open

ログイン中の端末が、Cernere の nonce を受付端末へ渡す。

| 項目 | 内容 |
|---|---|
| 口 | `POST /api/mfa/onsite/sessions` |
| 認証と認可 | 施設の LAN から来たこと。nonce は Cernere が確かめる |
| 副作用 | 確認待ちのセッションを一つ作る。5 分、メモリだけ |
| 使う相手 | `browser` (Cernere の `frontend/src/lib/composite-onsite.ts`) |
| 回数の上限 | 共通 |

要求は `nonce:文字列` で、必須、43 文字の base64url。ほかの項目は読まない。成功は 202 で、`sessionId:文字列, expiresAt:整数` (epoch ms)。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400 | `bad_request` | nonce の形が違う | 直す |
| 403 | `lan_required` | 施設の LAN でない | 会場の Wi-Fi につなぐ |
| 409 | `nonce_reused` | 同じ nonce の二度目 (始めてから 10 分) | ログイン画面から取り直す |
| 409 | `kiosk_busy` | ほかの人の確認中 | 別の受付端末を選ぶか、待つ |

| 入力・状況 | 期待結果 |
|---|---|
| 正しい nonce | 202。受付端末の `GET /kiosk/mfa/current` に出る |
| 確認中に別の nonce | 409 `kiosk_busy`。待ち行列にはしない |
| `x-forwarded-for` が付いた要求 | 403 `lan_required` |

### mfa.onsite.read

端末が、確認の状態を見る。

| 項目 | 内容 |
|---|---|
| 口 | `GET /api/mfa/onsite/sessions/:sessionId` |
| 認証と認可 | 施設の LAN から来たことと、推測できない `sessionId` |
| 副作用 | なし |
| 使う相手 | 公開しているリポに呼び出し元は無い (Cernere の画面は、結果を Cernere から受け取る) |

要求は path の `sessionId`。成功は 200 で、`state` と `error` ([形と語](kiosk.md#現地確認-mfa))。利用者の情報は返さない。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 403 | `lan_required` | 施設の LAN でない | 会場の Wi-Fi につなぐ |
| 404 | `session_not_found` | 無い。期限の後 5 分で消える | ログイン画面からやり直す |

| 入力・状況 | 期待結果 |
|---|---|
| 作った直後 | 200。`state` は `waiting` |
| 5 分を過ぎた直後 | 200。`state` は `expired` |

## 会場の登録

実装: `native/src/routes/venue_registration_routes.cpp`、`native/src/venue_registration/issue.cpp`、`native/src/cernere/attestation_submit.cpp`

### venue-registration.submit

新しく登録する人の端末が、会場の LAN に居ることを Cernere へ示す。

| 項目 | 内容 |
|---|---|
| 口 | `POST /api/venue-registration/sessions` |
| 認証と認可 | 施設の LAN から来たこと。Cernere へは service token (`venue-registration:submit`) で送る |
| 副作用 | nonce を使い切り、会場の証明を Cernere へ一回送る |
| 使う相手 | `browser` (Cernere の `frontend/src/lib/venue-registration-api.ts`)。5 秒で待つのをやめ、結果は Cernere で見る |
| 回数の上限 | 共通 |
| `timeoutMs` | 132000。service token の 120 秒と、送信の 10 秒に 2 秒を足した |

要求は `nonce:文字列` で、必須、43 文字の base64url。証明の形と、送るときの決まりは [会場の登録](../feature/venue-registration.md)にある。

```text
venue-registration
├─ sign                 nonce を使い切り、証明に署名する
└─ submit   after sign  Cernere が受け付ける
```

| 単位 | `after` | 必須 | 結果 | 失敗の理由 | 実行する所 | 上限の時間 |
|---|---|---|---|---|---|---|
| `sign` | - | 必須 | なし。証明は端末へ渡さない | 下の 400 と 409。受付の前に拒む | 自分 | 2 秒 |
| `submit` | `sign` | 必須 | なし。受け付けたかどうかだけ | `registration-refused` (再試行不可)、`cernere-unreachable` (残る副作用は `unknown`)、`service-token-unavailable`、`submit-unauthorized` | `cernere` の `POST /api/auth/login` と `POST /api/auth/venue-registration/attestations` | 130 秒 |

深さは 2、単位は最大 3。

成功は 202 で、`state: "submitted"`。Cernere が受け付けたことを示す。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400 | `bad_request` | nonce の形が違う | 直す |
| 403 | `lan_required` | 施設の LAN でない | 会場の Wi-Fi につなぐ |
| 409 | `nonce_reused` | 同じ nonce の二度目 (10 分)。失敗した後でも同じ | 登録の画面から取り直す |
| 422 | Cernere の語 | Cernere が拒んだ。[`mfa` の語](kiosk.md#現地確認-mfa)から `mfa_revision_changed` を除き、`organization_unknown` を足す | 語に従う |
| 502 | `purpose_not_allowed`、`service_token_unavailable`、`cernere_unreachable`、`submit_unauthorized`、`submit_failed` | 送れなかった | 登録の画面から取り直す |

| 入力・状況 | 期待結果 |
|---|---|
| 正しい nonce で、Cernere が受け取る | 202 |
| 同じ nonce の二度目 | 409 `nonce_reused`。Cernere を呼ばない |
| Cernere につながらない | 502 `cernere_unreachable` |

| 切り替え | 内容 |
|---|---|
| 今の口 | 最長 130 秒待って、一度に返す。画面は 5 秒で待つのをやめるが、送信は続く |
| 今の相手 | Cernere の登録の画面 |
| 変わること | 1 秒で「受け付けた。送信中」が返り、画面が先に諦めることが無くなる |
| 並べて動かす間 | Cernere の画面を替えるまで今の口を残す |

## Cocoiru のセッション

実装: `native/src/routes/cocoiru_routes.cpp`、`native/src/cocoiru/session_store.cpp`、`native/src/cernere/composite.cpp`

設定した会場だけで開く。形は、各サービスで共通の Cernere の `packages/native-composite` が決めているので、外を待っても `単発` とする。
この客は 15 秒で待つのをやめる。背景は [Cocoiru のセッション](../feature/cocoiru-scoped-native-session.md)、共通の検査は
[`checkin.cocoiru.attest`](checkin.md#checkincocoiruattest) と同じ (`invalid_native_origin`、`native_query_not_supported`)。

### native-session.exchange

Cocoiru が、Cernere の一回限りの code を、このサービスだけのセッションに換える。

| 項目 | 内容 |
|---|---|
| 口 | `POST /api/auth/native/exchange` |
| 認証と認可 | code と PKCE の verifier。会場の LAN。機微な経路 |
| 副作用 | code を使い切り、Cernere にセッションを結び付ける。前のセッションがあれば先に失効させる |
| 使う相手 | `cocoiru` |
| 回数の上限 | 共通。進行中は 32 件、セッションは 10,000 件まで |
| 待つ長さ | 最長 60 秒 (project のログイン 15、前の失効 10、交換 15、結び付け 10、後片付けの失効 10) |

要求は `content-type: application/json`。項目は次の二つだけで、ほかがあれば拒む。

| 項目 | 型 | 必須 | 値域 |
|---|---|---|---|
| `code` | 文字列 | 必須 | 43 文字の base64url |
| `code_verifier` | 文字列 | 必須 | 43〜128 文字。英数字と `-._~` |
| `authorization` (見出し) | `Bearer <前の sessionToken>` | 任意 | あれば先に失効させる |

成功は 200 で、`sessionToken:文字列` (43 文字)、`expiresAt:文字列` (ISO 8601、15 分以内)。Cernere の token は返さない。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400 | `invalid_json`、`invalid_native_exchange`、`code_and_s256_verifier_required` | 本文の形が違う | 直す |
| 401 | `native_session_required` | `authorization` の形が違う | 外すか直す |
| 401 | `native_authority_denied`、`invalid_native_session_binding` | Cernere が拒んだ、結び付けが合わない | ログインし直す |
| 403 | `same_lan_required` | 会場の LAN でない。交換の後にも確かめ、外れていれば失効させる | 会場の Wi-Fi につなぐ |
| 408 | `native_request_ended` | 相手が切った | ログインし直す |
| 415 | `json_required` | `content-type` が違う | 直す |
| 503 | `native_session_capacity` | 件数の上限 | 時間を置く |
| 503 | `native_exchange_revocation_unconfirmed`、`native_attendance_result_unconfirmed` | 結果を確かめられない | 同じ code を使わず、ログインし直す |

| 入力・状況 | 期待結果 |
|---|---|
| 正しい code と verifier | 200。`sessionToken` と `expiresAt` だけ |
| `userId` を足した本文 | 400 `code_and_s256_verifier_required`。Cernere を呼ばない |
| 使用済みの code | 401 `native_authority_denied` |

### native-session.logout

Cocoiru が、セッションを終える。

| 項目 | 内容 |
|---|---|
| 口 | `POST /api/auth/native/logout` |
| 認証と認可 | `sessionToken`。機微な経路。会場の Wi-Fi を離れた後でも、施設の LAN の中なら使える |
| 副作用 | この PC のセッションを先に消し、Cernere にも失効を伝える |
| 使う相手 | `cocoiru` |
| 待つ長さ | 最長 25 秒 (project のログイン 15、失効 10) |

要求は見出しの `authorization: Bearer <sessionToken>` だけで、本文は読まない。成功は 200 で、`ok: true`。もう無いセッションでも成功とする。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 401 | `native_session_required` | token が無い、形が違う | 済んだものとして扱う |
| 401 | `native_authority_denied` | Cernere では既に終わっている。この PC のセッションは消えている | 済んだものとして扱う |
| 503 | `native_attendance_result_unconfirmed` | Cernere の失効を確かめられない。この PC のセッションは消えている | 期限 (15 分) を待つ |

| 入力・状況 | 期待結果 |
|---|---|
| 有効なセッション | 200。以後 `checkin.cocoiru.attest` は 401 |
| 同じ token で二度目 | 200。Cernere を呼ばない |
