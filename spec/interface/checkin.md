---
title: 出席の API
type: interface
service: ostiarius
domain: checkin-verification
status: implemented
---

# 出席の API

来場者の端末で本人を確かめ、出席の証明に署名する口。共通の拒否、nonce、回数の上限、チェーンに共通の値は
[README](README.md#共通の決まり) に置く。受付端末から使う口は [kiosk.md](kiosk.md) にある。

## 出席の証明と送信

証明は `base64url(JSON) + "." + base64url(Ed25519 の署名)` で、中身は次の順に固定する。

| 項目 | 型 | 内容 |
|---|---|---|
| `sub` | 文字列 | Cernere の利用者 ID |
| `placeId`、`lanId` | 文字列 | 施設の ID、会場のゲートウェイの ID |
| `nonce` | 文字列 | 一回限りの値。Aedilis が二度目を拒む |
| `issuedAt` | 整数 | 署名した時刻 (epoch ms) |
| `method`、`assurance` | 文字列 | 確かめ方と強さ。`passkey` は `medium`、`session` と `password` は `low` |
| `purpose` | 文字列 | `attendance` |

出席を送る口は、Aedilis の `POST /api/checkin/gateway-verify` を一回だけ呼び、最長 10 秒待つ。結果を `attendance` に入れる。

| `status` | ほかの項目 | 意味 |
|---|---|---|
| `recorded` | `attendanceId:文字列`、`matchedReservation:文字列か null` | Aedilis が記録した |
| `failed` | `code:文字列` | 記録を確かめられない |

`code` は `AEDILIS_NOT_CONFIGURED`、`AEDILIS_URL_INVALID`、`AEDILIS_UNREACHABLE`、`AEDILIS_HTTP_<status>`、
`AEDILIS_RESPONSE_INVALID`、`ATTESTATION_PURPOSE_NOT_ATTENDANCE` のどれか。

チェーンでは、これを `record` という一つの単位にする。

| `error.kind` | `retryable` | 残る副作用 | 今の `code` |
|---|---|---|---|
| `attendance-unreachable` | 真 | `unknown`。Aedilis が記録した後に切れたかもしれない | `AEDILIS_UNREACHABLE`、`AEDILIS_RESPONSE_INVALID`、`AEDILIS_HTTP_5xx` |
| `attendance-refused` | 偽 | `none` | ほかの `AEDILIS_HTTP_<status>`、`ATTESTATION_PURPOSE_NOT_ATTENDANCE` |
| `attendance-not-configured` | 偽 | `none` | `AEDILIS_NOT_CONFIGURED`、`AEDILIS_URL_INVALID` |

## パスキー

実装: `native/src/routes/passkey_routes.cpp`、`native/src/checkin/passkey_checkin.cpp`

Cernere から写した公開鍵だけで確かめるので、照合そのものは外へ出ない。同じ形を、受付端末、職員の認証、現地確認 MFA も使う。

### checkin.passkey.begin

来場者の端末が、出席のためのパスキーの要求を受け取る。

| 項目 | 内容 |
|---|---|
| 口 | `POST /checkin/begin` |
| 認証と認可 | なし。本人の確認は finish の署名で行う |
| 副作用 | challenge を一つ覚える。既定は 2 分 (`OSTIARIUS_CHALLENGE_TTL_MS`) |
| 使う相手 | `browser` (Aedilis の `public/src/checkin.ts`) |
| 回数の上限 | 共通 |

要求の本文は読まない。

成功は 200 で、ブラウザの `navigator.credentials.get` に渡す JSON。

| 項目 | 型 | 内容 |
|---|---|---|
| `challenge` | 文字列 | 32 バイトの乱数 (base64url) |
| `rpId` | 文字列 | `OSTIARIUS_RP_ID` |
| `allowCredentials` | `{ id, transports?, type }[]` | 写しにある公開鍵の全部 |
| `timeout` | 整数 | 60000 |
| `userVerification` | 文字列 | `required` |

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 409 | `no_credentials` | 公開鍵の写しが一つも無い | Cernere との同期を待つ |

| 入力・状況 | 期待結果 |
|---|---|
| 公開鍵の写しがある | 200。`userVerification` は `required` |
| 写しが空 | 409 `no_credentials` |

### checkin.passkey.finish

来場者の端末が署名を返し、出席を記録する。

| 項目 | 内容 |
|---|---|
| 口 | `POST /checkin/finish` |
| 認証と認可 | WebAuthn の署名。origin は `OSTIARIUS_PWA_ORIGIN`、利用者の確認 (指紋など) を必須とする |
| 副作用 | challenge を使い切る。署名の回数の写しと監査の記録を書き、Aedilis に出席が残る |
| 使う相手 | `browser` (Aedilis の `public/src/checkin.ts`) |
| 回数の上限 | 共通 |
| `timeoutMs` | 12000。Aedilis の 10 秒に 2 秒を足した |

要求は `response:object` で、必須。ブラウザの `AuthenticationResponseJSON` をそのまま入れる。

```text
passkey-finish
├─ verify                 署名を確かめ、証明に署名する
└─ record   after verify  Aedilis が出席を記録する
```

| 単位 | `after` | 必須 | 結果 | 失敗の理由 | 実行する所 | 上限の時間 |
|---|---|---|---|---|---|---|
| `verify` | - | 必須 | `method, assurance` | 下の拒否の `error` の `_` を `-` にしたもの (`challenge-expired` など)。再試行不可 | 自分 | 2 秒 |
| `record` | `verify` | 必須 | `attendanceId, matchedReservation` | [上の表](#出席の証明と送信) | `aedilis` の `POST /api/checkin/gateway-verify` | 10 秒 |

深さは 2、単位は最大 3。`verify` の結果は「本人は確かめた」だけを示す。出席が付いたと画面に出してよいのは、根が
`succeeded` になってからとする。`response` か `response.id` が無い要求だけは、受付の前に断る。署名の誤りを段の失敗にするのは、
challenge を一度で使い切るので、応答が届かず出し直した画面にも同じ答えを返せるようにするため。

成功は 200。

| 項目 | 型 | 内容 |
|---|---|---|
| `ok` | 真偽 | `true` |
| `attestation` | 文字列 | 出席の証明。チェーンでは、送った後に使い道が無いので返さない |
| `attendance` | object | `status` は `recorded` |
| `method`、`assurance` | 文字列 | `passkey`、`medium` |

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400 | `bad_request` | `response` か `response.id` が無い、`clientDataJSON` を読めない | 要求を直す |
| 400 | `challenge_expired` | challenge が無い、期限切れ、使用済み | begin からやり直す |
| 401 | `unknown_credential` | 写しに無いパスキー | 登録と同期を確かめる |
| 401 | `assertion_failed` | 署名、origin、RP ID、利用者の確認、回数のどれかが合わない | begin からやり直す |
| 502 | 文章 | 本人は確かめたが、出席を確かめられない。`ok: false` と `attendance` (`failed`) が付く | 出席の一覧を確かめてから、やり直す |

| 入力・状況 | 期待結果 |
|---|---|
| 正しい署名で、Aedilis が記録する | 200。`attendance.status` は `recorded` |
| 同じ応答をもう一度送る | 400 `challenge_expired` |
| 正しい署名で、Aedilis につながらない | 502。`attendance.code` は `AEDILIS_UNREACHABLE`。outbox には積まない |

| 切り替え | 内容 |
|---|---|
| 今の口 | 最長 10 秒待って、200 か 502 を一度に返す |
| チェーンの口 | [本文に `ctx`、見出しに画面の鍵を付ける](screen-chains.md)。C++ 版にだけある |
| 今の相手 | Aedilis の出席の画面 |
| 変わること | 1 秒で「本人は確かめた」が分かり、記録の結果は後から届く |
| 並べて動かす間 | Aedilis の画面を替えるまで今の口を残す |

## 簡易チェックイン

実装: `native/src/routes/mobile_checkin_routes.cpp`、`native/src/checkin/login_checkin.cpp`

パスキーの無い来場者のための口。背景は [mobile-checkin のフォールバック](../feature/mobile-checkin-fallback.md)にある。

### checkin.mobile-page.show

会場の Wi-Fi の案内と、簡易チェックインの画面を見せる。

| 項目 | 内容 |
|---|---|
| 口 | `GET /mobile-checkin` |
| 認証と認可 | なし |
| 副作用 | なし |
| 使う相手 | `browser` |

要求は無い。成功は 200 の HTML。Wi-Fi の QR は `OSTIARIUS_WIFI_SSID` があるときだけ、入力欄は `password` を開き、
`AEDILIS_BASE_URL` を設定したときだけ出す。固有の拒否は無い。

| 入力・状況 | 期待結果 |
|---|---|
| `password` を開いていない | 入力欄の代わりに、使えないことの案内 |
| SSID が無い | QR の欄を出さない |

### checkin.wifi-qr.show

会場の Wi-Fi につなぐ QR の画像を返す。

| 項目 | 内容 |
|---|---|
| 口 | `GET /mobile-checkin/wifi-qr.png` |
| 認証と認可 | なし。Wi-Fi のパスワードが読み取れる画像を返す |
| 副作用 | なし |
| 使う相手 | `browser` (`/mobile-checkin`) |

要求は無い。成功は 200 の `image/png`。SSID が無ければ 404 `not_found`。

| 入力・状況 | 期待結果 |
|---|---|
| SSID とパスワードを設定 | WPA の形式の QR |
| SSID が空 | 404 |

### checkin.password.submit

来場者が、Cernere のメールアドレスとパスワードで出席を付ける。

| 項目 | 内容 |
|---|---|
| 口 | `POST /checkin/mobile-login`。`password` を開いた会場だけ |
| 認証と認可 | 本文のメールアドレスとパスワードを、Cernere の `POST /api/auth/login` で確かめる。機微な経路、nonce が要る |
| 副作用 | 監査の記録を書き、Aedilis に出席が残る |
| 使う相手 | `browser` (`/mobile-checkin`) |
| 回数の上限 | 共通 |
| `timeoutMs` | 30000。確認 8 秒、プロフィール 10 秒、記録 10 秒に 2 秒を足した |

要求は `email:文字列, password:文字列` で、どちらも必須、空は不可。

Cernere はパスワードでのログインを廃止し、410 を返す。そのため、今この口は必ず 401 になる。作り直す前に、残すかどうかを決める。

チェーンの形は、次の [`checkin.session.submit`](#checkinsessionsubmit) と同じで、`identify` の相手だけが違う。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400 | 文章 | どちらかが空 | 入力する |
| 401 | 文章 | Cernere が拒んだ、この方法が終わった (Cernere が 410)、MFA が要る、Cernere につながらない。どれかは文章で分ける | パスキーを使う。つながらなければ時間を置く |
| 502 | (`attendance` だけ) | 本人は確かめたが、出席を確かめられない | 出席の一覧を確かめる |

成功の応答は `checkin.session.submit` と同じ。

| 入力・状況 | 期待結果 |
|---|---|
| nonce を付けない | 400 `nonce_required`。Cernere を呼ばない |
| Cernere が 410 を返す | 401。パスワードでのチェックインは終わったという文章。証明を作らない |
| Cernere が `mfaRequired` を返す | 401。MFA のアカウントでは使えないという文章 |

| 切り替え | 内容 |
|---|---|
| 今の口 | 最長 28 秒待って、一度に返す |
| 今の相手 | この PC が配る `/mobile-checkin` の画面だけ |
| 変わること | 廃止するなら口が無くなる。残すなら、確認と記録が別々に届く |
| 並べて動かす間 | 画面を同時に替えられるので、並べない |

### checkin.session.submit

来場者が、Cernere のログイン済みの access token で出席を付ける。

| 項目 | 内容 |
|---|---|
| 口 | `POST /checkin/session`。`session` を開いた会場だけ |
| 認証と認可 | access token を Cernere の `GET /api/auth/me` で確かめる。機微な経路、nonce が要る |
| 副作用 | 監査の記録を書き、Aedilis に出席が残る |
| 使う相手 | `browser` (Cernere の `/checkin`) |
| 回数の上限 | 共通 |
| `timeoutMs` | 30000。`checkin.password.submit` と同じ根拠 |

要求は、`authorization: Bearer <token>` か、本文の `accessToken:文字列`。どちらかが必須で、見出しを先に使う。

```text
login-checkin
├─ identify                  Cernere で本人を確かめ、証明に署名する
├─ profile   after identify  学科と学年を読む
└─ record    after identify  Aedilis が出席を記録する
```

| 単位 | `after` | 必須 | 結果 | 失敗の理由 | 実行する所 | 上限の時間 |
|---|---|---|---|---|---|---|
| `identify` | - | 必須 | `method, assurance` | `identity-refused` (再試行不可)、`identity-unavailable` (再試行可)。残る副作用は無い | `cernere` の `GET /api/auth/me` (`checkin.password.submit` では `POST /api/auth/login`) | 8 秒 |
| `profile` | `identify` | 任意 | `departmentName:文字列, grade:数値` | `profile-unavailable` (再試行可) | `cernere` の WebSocket `managed_project.get_user_data` | 10 秒 |
| `record` | `identify` | 必須 | `attendanceId, matchedReservation` | [上の表](#出席の証明と送信) | `aedilis` の `POST /api/checkin/gateway-verify` | 10 秒 |

深さは 2、単位は最大 4。`profile` が失敗しても `record` は進める。

成功は 200。

| 項目 | 型 | 内容 |
|---|---|---|
| `profile` | `{ departmentName, grade }` か null | 氏名は返さない。読めなければ null |
| `attendance` | object | [上の表](#出席の証明と送信) |

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400 | `accessToken is required` | token が無い | 付けて出し直す |
| 401 | 文章 | Cernere が token を認めない、Cernere につながらない | ログインし直す |
| 502 | (`attendance` だけ) | 本人は確かめたが、出席を確かめられない | 出席の一覧を確かめる |

| 入力・状況 | 期待結果 |
|---|---|
| 有効な token で、プロフィールだけ読めない | 200。`profile` は null、`attendance.status` は `recorded` |
| 期限切れの token | 401。証明を作らない |
| Aedilis が 403 を返す | 502。`attendance.code` は `AEDILIS_HTTP_403` |

| 切り替え | 内容 |
|---|---|
| 今の口 | 最長 28 秒待って、一度に返す |
| チェーンの口 | [本文に `ctx`、見出しに画面の鍵を付ける](screen-chains.md)。C++ 版にだけある。nonce は送るたびに新しいものが要る |
| 今の相手 | Cernere の `frontend/src/pages/CheckinPage.tsx` |
| 変わること | 確認、プロフィール、記録が別々に届く |
| 並べて動かす間 | `ctx` の無い要求には、今までどおり一度に返す |

## 会場の LAN の証明

どちらも、出席の証明を返すだけで、記録はしない。返した証明を GLab が受け取り、本人、署名、期限、nonce を確かめる。
設定したインタフェースに同じサブネットから届いた接続だけを受ける。応答は `method: session`、`assurance: low`。

### checkin.cocoiru.attest

実装: `native/src/routes/cocoiru_routes.cpp`、`native/src/cocoiru/session_store.cpp`、`native/src/cernere/composite.cpp`

Cocoiru の画面が、会場に居ることの証明を受け取る。背景は [Cocoiru の会場の出席](../feature/cocoiru-lan-attendance.md)にある。

| 項目 | 内容 |
|---|---|
| 口 | `POST /checkin/cocoiru`。設定した会場だけ |
| 認証と認可 | [`native-session.exchange`](lan-api.md#native-sessionexchange) の `sessionToken` を `authorization: Bearer` に入れる。操作ごとに Cernere の許可 (`attendance.cocoiru.attest`) を取る。機微な経路 |
| 副作用 | Cernere の許可を一つ使い切り、監査の記録を書く |
| 使う相手 | `cocoiru` |
| 回数の上限 | 共通 |
| `timeoutMs` | 47000。project のログイン 15 秒、確認 10 秒、許可 10 秒、消費 10 秒に 2 秒を足した |

要求は、`content-type: application/json` の空の object `{}`。ほかの項目とクエリは受けない。本文のバイト列の要約を、Cernere の許可に結び付ける。

```text
cocoiru-attest
├─ check                       セッションがまだ有効かを確かめる
├─ authorize  after check      操作の許可を取る
├─ consume    after authorize  許可を使い切る
└─ sign       after consume    証明に署名し、監査に残す
```

| 単位 | `after` | 必須 | 結果 | 失敗の理由 | 実行する所 | 上限の時間 |
|---|---|---|---|---|---|---|
| `check` | - | 必須 | なし。確認だけ | `session-ended` (再試行不可)、`authority-unavailable` (再試行可) | `cernere` の `POST /api/auth/service/check` | 25 秒 (project のログインを含む) |
| `authorize` | `check` | 必須 | なし。許可の値は秘密 | `not-authorized` (再試行不可) | `cernere` の `POST /api/auth/service/authorize` | 10 秒 |
| `consume` | `authorize` | 必須 | なし。確認だけ | `not-authorized` (再試行不可)、`authority-unavailable`。残る副作用は `unknown` | `cernere` の `POST /api/auth/service/consume` | 10 秒 |
| `sign` | `consume` | 必須 | なし。証明は根の `data` に入れる | `left-venue` (再試行不可) | 自分 | 2 秒 |

深さは 2、単位は最大 5。どの単位もやり直さない。

成功は 200 で、`attestation:文字列`。固有の拒否のうち、処理に入ってからの失敗には `retryable: false` が付く。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400 | `native_query_not_supported`、`invalid_json`、`empty_attendance_request_required` | クエリがある、JSON でない、`{}` でない | 要求を直す |
| 401 | `native_session_required`、`native_session_ended`、`native_session_changed`、`native_authority_denied` | セッションが無い、切れた、変わった、Cernere が拒んだ | ログインし直す |
| 403 | `invalid_native_origin`、`same_lan_required` | 違う `Origin`、会場の LAN でない | 会場の Wi-Fi につなぐ |
| 408 | `native_request_ended` | 相手が接続を切った | 出し直す |
| 415 | `json_required` | `content-type` が JSON でない | 直す |
| 503 | `native_attendance_result_unconfirmed` | Cernere につながらない、結果が分からない | 自動ではやり直さない |

| 入力・状況 | 期待結果 |
|---|---|
| 有効なセッションで `{}` を送る | 200。`attestation` だけを返す |
| `{"userId":"example"}` を送る | 400 `empty_attendance_request_required`。Cernere を呼ばない |
| Cernere が許可を断る (403) | 401 `native_authority_denied`。セッションを捨てる |

| 切り替え | 内容 |
|---|---|
| 今の口 | 最長 45 秒待って、一度に返す |
| 今の相手 | Cocoiru |
| 変わること | 1 秒で返らなければ `pending` になり、証明は後から届く。証明は作ってから 120 秒を過ぎると下流が拒む |
| 並べて動かす間 | Cocoiru を替えるまで今の口を残す |

### checkin.automatic.attest

実装: `native/src/routes/automatic_checkin_routes.cpp`、`native/src/checkin/automatic_attendance.cpp`

GLab の画面が、GLab の発行した短い証明を会場へ直接送り、会場に居ることの証明を受け取る。
背景は [GLab の自動の出席](../feature/glab-automatic-facility-attendance.md)にある。

| 項目 | 内容 |
|---|---|
| 口 | `POST /checkin/automatic`。設定した会場だけ |
| 認証と認可 | GLab と共有する鍵の HMAC-SHA256。機微な経路。`Origin` は GLab の画面だけ |
| 副作用 | 使った nonce を期限まで覚える (最大 10,000 件、メモリだけ) |
| 使う相手 | `browser` (GLab の画面) |
| 回数の上限 | 共通 |

要求は `challenge:文字列` で、必須、8,192 バイトまで。`base64url(JSON) + "." + base64url(HMAC)` の形で、中身は次のとおり。

| 項目 | 型 | 必須 | 値域 |
|---|---|---|---|
| `purpose` | 文字列 | 必須 | `glab-facility-attendance` |
| `sub` | 文字列 | 必須 | 1〜512 文字 |
| `facilityId`、`lanId` | 文字列 | 必須 | この会場の値 |
| `nonce` | 文字列 | 必須 | base64url で 16〜128 文字 |
| `issuedAt`、`expiresAt` | 数値 | 必須 | epoch ms。過去に発行され、まだ期限内で、長さは 60 秒まで |

成功は 200 で、`attestation:文字列`。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400 | `challenge_required` | `challenge` が文字列でない | 要求を直す |
| 401 | `invalid_challenge` | 署名、期限、宛先のどれかが合わない | GLab から取り直す |
| 403 | `same_lan_required` | 会場の LAN でない | 会場の Wi-Fi につなぐ |
| 409 | `challenge_replayed` | 同じ nonce の二度目 | GLab から取り直す |
| 503 | `busy` | 覚えている nonce が 10,000 件 | 時間を置く |

| 入力・状況 | 期待結果 |
|---|---|
| 正しい `challenge` を会場から送る | 200 |
| 同じ `challenge` をもう一度送る | 409 `challenge_replayed` |
| ほかの施設あての `challenge` | 401 `invalid_challenge` |
