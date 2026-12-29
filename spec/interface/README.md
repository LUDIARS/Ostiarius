---
title: Ostiarius の API
type: interface
service: ostiarius
domain: gateway-bootstrap
status: implemented
---

# Ostiarius の API

C++ 版 (`native/`) が外へ開く口の一覧と、共通の決まりを置く。書き方は AIFormat の `FORMAT_API.md`、
チェーンの意味は AIFormat の `protocol/stateful-process-chain.md` に従う。

| 文書 | 内容 |
|---|---|
| [checkin.md](checkin.md) | 出席の口 |
| [kiosk.md](kiosk.md) | 受付端末の画面、近接、顔とパスキーの照合の口 |
| [staff-enroll.md](staff-enroll.md) | 職員の認証、登録、審査、名簿、同期の口 |
| [lan-api.md](lan-api.md) | `/api/` の口と、公開鍵の口 |
| [tls-cli.md](tls-cli.md) | `ostiarius-native` のサブコマンド |
| [screen-chains.md](screen-chains.md) | 画面から始めるチェーンの運び方と、続きを読む口 |

相手側の口と、背景を書いた文書は次のとおり。

| 文書 | 内容 |
|---|---|
| [http-checkin.md](http-checkin.md)、[http-identity.md](http-identity.md) | Node 版のときに書いた出席と本人確認の口。応答の形が本書と違うときは、本書と定義の文書を正とする |
| [face-sidecar.md](face-sidecar.md) | 顔の判定をする別プロセスの口 |
| [aedilis-gateway-registry.md](aedilis-gateway-registry.md) | Aedilis への公開鍵の登録 |
| [cernere-passkey-export.md](cernere-passkey-export.md)、[cernere-face-template.md](cernere-face-template.md) | Cernere からの公開鍵、名簿、同意、失効指示の取得 |
| [cernere-service-link.md](cernere-service-link.md) | 上の取得と撤回を、HTTP の代わりに一本の接続で運ぶ形 |
| [LAN 内 HTTPS と LAN URL](../feature/lan-https-and-lan-url.md) | 守りの理由と、残る危険 |

## 共通の決まり

実装: `native/src/server/{app,portus_server,service}.cpp`、`native/src/http_security/`

### 待ち受け

| 設定 | 待ち受け |
|---|---|
| `OSTIARIUS_TLS_MODE=off` | `0.0.0.0` の `OSTIARIUS_PORT` で HTTP |
| `required` | 同じ番号で HTTPS だけ。HTTP へは落ちない |
| `required` と `OSTIARIUS_LAN_HTTPS_PORT` | `127.0.0.1` の `OSTIARIUS_PORT` で HTTP、`0.0.0.0` の別番号で HTTPS |

### 確かめる順序

1〜6 は、見出しだけを見て決める。断る要求の本文は読まない。どの応答にも防御の見出し (CSP など) が付き、
口が自分で決めなければ `cache-control: no-store` になる。

1. 要求先の文字列を読む。読めなければ、本文の無い 400。
2. `Host` が許可した名前か。違えば 421 `misdirected_host`。
3. `Origin` が許可した相手か。違えば 403 `origin_not_allowed`。
4. 回数の上限。超えたら 429 `rate_limited`。
5. 機微な経路なら、施設の LAN か、TLS か loopback か。
6. nonce が要る口なら、nonce を使い切る。
7. 本文の大きさ。超えたら 413。
8. 口ごとの検査と処理。

`HEAD` は `GET` として扱う。知らない method と path の組は 404 `not_found` とする。

### 接続の分類

| 分類 | 条件 |
|---|---|
| `tls` | TLS で受けた |
| `loopback` | 平文で、接続元が loopback で、中継を示す見出しが無い |
| `insecure` | それ以外の平文 |

「施設の LAN」は、接続元が私設アドレスか loopback で、中継を示す見出し (`x-forwarded-for` など 7 種) が無いこととする。
接続元が分からない要求は、どちらにも認めない。

### 経路の分類

| 分類 | 口 | 要ること |
|---|---|---|
| 機微 | `/kiosk/proximity` の下、顔のフレームの 3 つの口、`/identity/{enroll,face-photo,review,staff,admin}` の下、`/checkin/{mobile-login,session,cocoiru,automatic}`、`/api/auth/native/{exchange,logout}` | 施設の LAN (違えば 403 `lan_only`)、かつ `tls` か `loopback` (違えば 403 `secure_transport_required`) |
| nonce が要る | `POST` の `/identity/session`、`/kiosk/identity/session`、`/checkin/mobile-login`、`/checkin/session` | [`lan.nonce.issue`](lan-api.md#lannonceissue) の値を `x-ostiarius-nonce` に入れる |
| 回数を数える | 各定義の「回数の上限」に「共通」とある口 | 接続元ごとに 60 秒で 30 回。表の口を全部まとめて数える |
| 会場の LAN | `/checkin/cocoiru`、`/checkin/automatic`、`/api/auth/native/exchange` | 設定したインタフェースに、同じサブネットから直接届いたこと (違えば 403 `same_lan_required`) |

回数を数えないのは `loopback` の要求だけで、同じ PC からでも TLS で来れば数える。接続元が分からない要求は、
まとめて一つの相手として数える。

### Host と Origin

- `Host` は `localhost`、`127.0.0.1`、`[::1]`、この PC の IPv4 アドレス、`OSTIARIUS_LAN_HOSTNAME`。番号は省くか、待ち受けている番号とする。
- `Origin` が無い要求と、`Host` と同じ要求は通す。ほかは次の一つだけを許す。`*` と `null` は認めない。

| path | 許す `Origin` |
|---|---|
| `/api/mfa/onsite/`、`/api/venue-registration/` の下 | `CERNERE_FRONTEND_URL` |
| `/checkin/automatic` | `OSTIARIUS_GLAB_ORIGIN` |
| それ以外 | `OSTIARIUS_PWA_ORIGIN` |

別の origin から使える method は `GET`、`POST`、`OPTIONS`。資格情報つき (cookie) の CORS は許さない。

### 資格

| 資格 | 渡し方 | 有効な時間 |
|---|---|---|
| 受付端末 | 平文の `loopback` なら不要。`tls` なら `x-ostiarius-kiosk` に共有 token、または `ostiarius_kiosk_session` の cookie。`insecure` では認めない | cookie は 1 時間。`/kiosk` の下にだけ送られる |
| 職員 | `x-ostiarius-staff` に [`staff.login.finish`](staff-enroll.md#staffloginfinish) の `staffSession` | 10 分。延びない |
| パスキー | WebAuthn の応答そのもの | challenge ごとに一回 |

### 本文の上限

| 口 | 上限 | 超えたとき |
|---|---|---|
| 既定 | 1 MiB | 413 `payload_too_large` |
| 顔のフレーム (`…/face/frame` の 3 つと `/identity/enroll/frame`) | 全体 8 MiB、画像 200,000 バイト | 全体は 413、画像は 400 `bad_request` |
| `/identity/enroll/photo` | 全体 32 MiB、画像 2,000,000 バイト | 全体は 413、画像は 415 `unsupported_photo` |
| `/kiosk/proximity` の下の `POST` | 32,768 バイト | 413。本文は文字列 |
| Cocoiru の 3 つの口 | 4,096 バイト | 413 `native_body_too_large` |

JSON を受ける口へは、`content-type: application/json` で送る。

### error の形

ふつうは `{ "error": "<語>" }` とする。パスキーの口は、補足を `code` に入れることがある。
次は形が違う。

- 出席の口の一部は、`error` に利用者へ見せる文章を入れる。定義に「文章」と書く。
- Cocoiru の口は、処理に入ってからの失敗に `retryable: false` を足す。
- 処理の待ち行列があふれたときの 503 は、文字列の本文 (`text/plain`) で返る。HTTP の部品 (Portus) が返す応答で、このリポでは形を替えられない。

### 共通の拒否

定義の「固有の拒否」には、この表と同じものを書かない。

| status | `error` | 条件 | 復旧 |
|---|---|---|---|
| 400 | (本文なし) | 要求先の文字列を読めない | 要求を直す |
| 400 | `nonce_required` | nonce が要る口で、見出しが無い | nonce を取って出し直す |
| 401 | `kiosk_unauthorized`、`staff_unauthorized` | 口に要る資格が無い、切れた | `/kiosk` を開き直す。職員は認証し直す |
| 403 | `origin_not_allowed` | 許可していない `Origin` | 設定した画面から使う |
| 403 | `lan_only`、`secure_transport_required` | 機微な経路の条件に合わない | 施設の LAN から TLS で使う |
| 404 | `not_found` | 知らない口。設定で閉じている口も同じ | 設定を確かめる |
| 409 | `nonce_rejected` | nonce が未発行、期限切れ、使用済み | nonce を取り直す |
| 413 | `payload_too_large` | 本文の上限 | 小さくする |
| 421 | `misdirected_host` | 許可していない `Host` | 案内された URL を使う |
| 429 | `rate_limited` | 回数の上限。`retry-after` に秒数 | その秒数を待つ |
| 500 | `internal_error` | 処理の中の例外。`multipart/form-data` を読めないときも含む | 入力を確かめ、続くなら運用者へ |
| 503 | (文字列) | 待ち行列があふれた、停止中 | 時間を置く |

### 一度に一つだけ処理する仕組み (Turn)

口の処理と定期の仕事は、一つの実行権を取り合い、一度に一つだけ進む。ほかのサービスへの HTTP と、Cernere の
WebSocket の答えを待つ間だけ、実行権を手放す。待ち終わると取り直してから続ける。

- 外を待っている間、ほかの要求は進む。長い待ちが実行権を止めることは無い。
- 長い待ちは、ワーカーを一つ塞ぐ。ワーカーは待ち受けごとに 16 で、16 件が同時に外を待つと、`/api/health` を含む
  ほかの要求は、どれかが終わるまで始まらない。
- Cernere の service token の取得は、同時に何件来ても一回にまとめる。待っている要求は、みな同じ取得を待つ。
- 待っている間に、セッションの期限が切れたり、登録が取り消されたりすることがある。待った後に確かめ直すかどうかは、
  口ごとに決まる。
- 停止するときは、外への HTTP を打ち切り、Cernere との接続を使う会場ではその答えを最長 1 秒、受けた要求の応答を最長 10 秒待つ。

### 外を待つ長さ

| 相手 | 上限 |
|---|---|
| Aedilis への出席の送信 | 10 秒 |
| Cernere への MFA と会場登録の証明の送信 | 10 秒 |
| Cernere のプロフィールの WebSocket | 10 秒 |
| Cocoiru 用の Cernere の口 | 交換と project のログインは 15 秒、ほかは 10 秒 |
| そのほかの Cernere の口のうち、画面や相手が待つもの (service token、ログイン、照会、authCode、同意の文面と記録、名簿) | 8 秒 |
| 裏で動く同期、登録、再送 (失効指示、同意の写し、同意の撤回、出席の再送、Aedilis への公開鍵の登録) | 15 秒 |
| 顔の判定の別プロセス | 判定は 8 秒、`/v1/health` は 1 秒 |
| パスキーの公開鍵の同期 | 120 秒 (HTTP クライアントの既定)。裏で動く |

再送は、outbox に積んだ出席 (30 秒ごとに見る) と同意の撤回 (60 秒ごとに見る) だけにある。口の中では再送しない。

### チェーンに共通の値

画面から始める形は [screen-chains.md](screen-chains.md) に置く。`チェーンか一度` の口は、本文に `ctx` があればその形で受け、無ければ
一つの応答で最後まで待つ。`チェーン (運び方は未確定)` の口は定義だけを置き、今は一つの応答で最後まで待つ。
今の動きは、各定義の「切り替え」に書く。定義に書かない値は次のとおり。

| 項目 | 内容 |
|---|---|
| `waitMs` | 1000 |
| `timeoutMs` | 外を待つ上限を順に足し、自分の処理の分として 2 秒を加えた。待ちの上限を短くしたら、これも短くする |
| `retainMs` | 3600000 |
| `durable` | 副作用があるので `true`。パスワード、token、認証コード、写真は記録に残さず、続けられなければ `interrupted` で終える |
| `cancel` | `none`。外への要求を途中で取り消す手段が無い |
| 同時に進める数 | 職員の操作で 16、ログイン前の画面の操作で 16。超えたら `CHAIN_BUSY` |

どのチェーンも、1 秒以内に終われば終端の応答一つで答え、過ぎれば `pending` で答え、残りは後から渡す。
途中で必須の単位が失敗すれば、後ろの単位は `skipped`、根は `failed` (`child-failed`) になる。
定義の受け入れケースには、その API に固有のものだけを書く。

次の口は、外を待っても `単発` とする。

- **顔のフレームと写真。** 一枚の結果は、画面がすぐ次の一枚を撮るために使う。進み具合は、本人確認のセッションか登録の
  セッションが持っている。遅れた一枚を後から届けても使い道が無く、画像を保持する理由も無い。
- **`/api/health`。** 監視が一回の応答で判断する口であり、後から届く形にできない。
- **`/api/auth/native/{exchange,logout}`。** 形は Cernere の `packages/native-composite` が決め、各サービスで共通に使う。
  結果が資格そのものなので、保持もしない。

## 一覧

`waitMs` は全部 1000。使う相手の `(なし)` は、公開しているリポに呼び出し元が見つからないことを示す。

### 出席

| 名前 | 口 | 答え方 | `timeoutMs` | 副作用 | 使う相手 |
|---|---|---|---|---|---|
| [`checkin.passkey.begin`](checkin.md#checkinpasskeybegin) | `POST /checkin/begin` | 単発 | - | あり | `browser` (Aedilis の画面) |
| [`checkin.passkey.finish`](checkin.md#checkinpasskeyfinish) | `POST /checkin/finish` | チェーンか一度 | 12000 | あり | `browser` (Aedilis の画面) |
| [`checkin.mobile-page.show`](checkin.md#checkinmobile-pageshow) | `GET /mobile-checkin` | 単発 | - | なし | `browser` |
| [`checkin.wifi-qr.show`](checkin.md#checkinwifi-qrshow) | `GET /mobile-checkin/wifi-qr.png` | 単発 | - | なし | `browser` |
| [`checkin.password.submit`](checkin.md#checkinpasswordsubmit) | `POST /checkin/mobile-login` | チェーン (運び方は未確定) | 30000 | あり | `browser` (`/mobile-checkin`) |
| [`checkin.session.submit`](checkin.md#checkinsessionsubmit) | `POST /checkin/session` | チェーンか一度 | 30000 | あり | `browser` (Cernere の `/checkin`) |
| [`checkin.cocoiru.attest`](checkin.md#checkincocoiruattest) | `POST /checkin/cocoiru` | チェーン (運び方は未確定) | 47000 | あり | `cocoiru` |
| [`checkin.automatic.attest`](checkin.md#checkinautomaticattest) | `POST /checkin/automatic` | 単発 | - | あり | `browser` (GLab の画面) |

### 受付端末

| 名前 | 口 | 答え方 | `timeoutMs` | 副作用 | 使う相手 |
|---|---|---|---|---|---|
| [`kiosk.page.show`](kiosk.md#kioskpageshow) | `GET /kiosk` | 単発 | - | あり | `browser` |
| [`kiosk.passkey-qr.show`](kiosk.md#kioskpasskey-qrshow) | `GET /kiosk/passkey-qr/:sessionId` | 単発 | - | なし | `browser` |
| [`identity.session.create`](kiosk.md#identitysessioncreate) | `POST /identity/session`、`POST /kiosk/identity/session` | 単発 | - | あり | `browser` |
| [`identity.session.read`](kiosk.md#identitysessionread) | `GET /identity/session/:id`、`GET /kiosk/identity/session/:id` | 単発 | - | なし | `browser` |
| [`identity.passkey.begin`](kiosk.md#identitypasskeybegin) | `POST /identity/passkey/begin`、`POST /kiosk/identity/passkey/begin` | 単発 | - | あり | (なし) |
| [`identity.passkey.finish`](kiosk.md#identitypasskeyfinish) | `POST /identity/passkey/finish`、`POST /kiosk/identity/passkey/finish` | チェーン (運び方は未確定) | 12000 | あり | (なし) |
| [`identity.passkey.register-hint`](kiosk.md#identitypasskeyregister-hint) | `GET /identity/passkey/register-hint`、`GET /kiosk/identity/passkey/register-hint` | 単発 | - | なし | `browser` |
| [`identity.face.frame`](kiosk.md#identityfaceframe) | `POST /identity/face/frame`、`POST /kiosk/identity/face/frame` | 単発 | - | あり | `browser` |
| [`kiosk.proximity.capabilities`](kiosk.md#kioskproximitycapabilities) | `GET /kiosk/proximity/capabilities` | 単発 | - | なし | `browser` |
| [`kiosk.proximity.begin`](kiosk.md#kioskproximitybegin) | `POST /kiosk/proximity/:sessionId/begin` | 単発 | - | あり | `browser` |
| [`kiosk.proximity.finish`](kiosk.md#kioskproximityfinish) | `POST /kiosk/proximity/:sessionId/finish` | チェーン (運び方は未確定) | 12000 | あり | `browser` |
| [`kiosk.mfa.current`](kiosk.md#kioskmfacurrent) | `GET /kiosk/mfa/current` | 単発 | - | なし | `browser` |
| [`kiosk.mfa.face-frame`](kiosk.md#kioskmfaface-frame) | `POST /kiosk/mfa/:sessionId/face/frame` | 単発 | - | あり | `browser` |
| [`kiosk.mfa.passkey-begin`](kiosk.md#kioskmfapasskey-begin) | `POST /kiosk/mfa/:sessionId/passkey/begin` | 単発 | - | あり | `browser` |
| [`kiosk.mfa.passkey-finish`](kiosk.md#kioskmfapasskey-finish) | `POST /kiosk/mfa/:sessionId/passkey/finish` | チェーン (運び方は未確定) | 20000 | あり | `browser` |

### 職員と登録

| 名前 | 口 | 答え方 | `timeoutMs` | 副作用 | 使う相手 |
|---|---|---|---|---|---|
| [`staff.login.begin`](staff-enroll.md#staffloginbegin) | `POST /identity/staff/begin` | 単発 | - | あり | `browser` |
| [`staff.login.finish`](staff-enroll.md#staffloginfinish) | `POST /identity/staff/finish` | 単発 | - | あり | `browser` |
| [`staff.roster.list`](staff-enroll.md#staffrosterlist) | `GET /identity/staff/roster` | 単発 | - | なし | (なし) |
| [`staff.face-photo.show`](staff-enroll.md#staffface-photoshow) | `GET /identity/face-photo/:userId` | 単発 | - | あり | `browser` |
| [`staff.attendance.override`](staff-enroll.md#staffattendanceoverride) | `POST /identity/staff/override` | チェーン (運び方は未確定) | 12000 | あり | (なし) |
| [`staff.identity.sync`](staff-enroll.md#staffidentitysync) | `POST /identity/admin/sync` | チェーン (運び方は未確定) | 40000 | あり | (なし) |
| [`enroll.session.start`](staff-enroll.md#enrollsessionstart) | `POST /identity/enroll/start` | チェーンか一度 | 26000 | あり | `browser` |
| [`enroll.consent.record`](staff-enroll.md#enrollconsentrecord) | `POST /identity/enroll/consent` | チェーンか一度 | 10000 | あり | `browser` |
| [`enroll.frame.add`](staff-enroll.md#enrollframeadd) | `POST /identity/enroll/frame` | 単発 | - | あり | `browser` |
| [`enroll.photo.add`](staff-enroll.md#enrollphotoadd) | `POST /identity/enroll/photo` | 単発 | - | あり | `browser` |
| [`enroll.template.commit`](staff-enroll.md#enrolltemplatecommit) | `POST /identity/enroll/commit` | 単発 | - | あり | `browser` |
| [`enroll.session.cancel`](staff-enroll.md#enrollsessioncancel) | `DELETE /identity/enroll/:enrollId` | 単発 | - | あり | `browser` |
| [`enroll.registration.delete`](staff-enroll.md#enrollregistrationdelete) | `DELETE /identity/enroll/registration/:userId` | 単発 | - | あり | (なし) |
| [`review.candidates.list`](staff-enroll.md#reviewcandidateslist) | `GET /identity/review/candidates` | チェーン (運び方は未確定) | 18000 | なし | `browser` |
| [`review.reenroll.start`](staff-enroll.md#reviewreenrollstart) | `POST /identity/review/reenroll/start` | チェーンか一度 | 26000 | あり | `browser` |
| [`review.application.approve`](staff-enroll.md#reviewapplicationapprove) | `POST /identity/review/approve` | 単発 | - | あり | `browser` |
| [`review.application.reject`](staff-enroll.md#reviewapplicationreject) | `POST /identity/review/reject` | 単発 | - | あり | `browser` |

### LAN の API

| 名前 | 口 | 答え方 | `timeoutMs` | 副作用 | 使う相手 |
|---|---|---|---|---|---|
| [`service.health.read`](lan-api.md#servicehealthread) | `GET /api/health` | 単発 | - | なし | `excubitor`、`glab` |
| `ReadChain` | [`GET /api/chains/{chain}/{call}`](screen-chains.md#続きの読み方) | 単発 | - | なし | (なし) |
| `CancelChain` | [`POST /api/chains/{chain}/{call}/cancel`](screen-chains.md#続きの読み方) | 単発 | - | なし | (なし) |
| [`service.location.read`](lan-api.md#servicelocationread) | `GET /api/location` | 単発 | - | なし | (なし) |
| [`service.public-key.read`](lan-api.md#servicepublic-keyread) | `GET /gateway-public-key` | 単発 | - | なし | 運用者 |
| [`lan.nonce.issue`](lan-api.md#lannonceissue) | `POST /api/lan/nonce` | 単発 | - | あり | `browser` |
| [`mfa.onsite.open`](lan-api.md#mfaonsiteopen) | `POST /api/mfa/onsite/sessions` | 単発 | - | あり | `browser` (Cernere の画面) |
| [`mfa.onsite.read`](lan-api.md#mfaonsiteread) | `GET /api/mfa/onsite/sessions/:sessionId` | 単発 | - | なし | (なし) |
| [`venue-registration.submit`](lan-api.md#venue-registrationsubmit) | `POST /api/venue-registration/sessions` | チェーン (運び方は未確定) | 20000 | あり | `browser` (Cernere の画面) |
| [`native-session.exchange`](lan-api.md#native-sessionexchange) | `POST /api/auth/native/exchange` | 単発 | - | あり | `cocoiru` |
| [`native-session.logout`](lan-api.md#native-sessionlogout) | `POST /api/auth/native/logout` | 単発 | - | あり | `cocoiru` |

### CLI

| 名前 | 口 | 答え方 | `timeoutMs` | 副作用 | 使う相手 |
|---|---|---|---|---|---|
| [`cli.serve`](tls-cli.md#cliserve) | `ostiarius-native serve` | 単発 | - | あり | `excubitor` |
| [`cli.version`](tls-cli.md#cliversion) | `ostiarius-native version` | 単発 | - | なし | `cli` |
| [`cli.tls.issue`](tls-cli.md#clitlsissue) | `ostiarius-native tls issue` | チェーン (運び方は未確定) | 900000 | あり | `cli` |
| [`cli.tls.renew`](tls-cli.md#clitlsrenew) | `ostiarius-native tls renew` | チェーン (運び方は未確定) | 900000 | あり | `cli` |

設定があるときだけ開く口は次のとおり。閉じている間は 404 `not_found` になる。

| 口 | 開く条件 |
|---|---|
| `POST /checkin/mobile-login` | `OSTIARIUS_LEGACY_METHODS` に `password` |
| `POST /checkin/session` | `OSTIARIUS_LEGACY_METHODS` に `session` |
| `POST /checkin/cocoiru`、`POST /api/auth/native/{exchange,logout}` | TLS と `OSTIARIUS_COCOIRU_LAN_INTERFACE` |
| `POST /checkin/automatic` | TLS、`OSTIARIUS_GLAB_ATTENDANCE_SECRET`、`OSTIARIUS_GLAB_ORIGIN`、`OSTIARIUS_COCOIRU_LAN_INTERFACE` |
