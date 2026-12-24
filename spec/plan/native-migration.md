# Ostiarius の C++ 移行 (native/) — 調査と計画

2026-12-13 調査。Excubitor (`spec/plan/native-migration.md`)・Discutere (`native/docs/PORTING.md`) の
C++ 移行と同じ流儀で進める前提で、Ostiarius 固有の論点を洗い出した。
この文書はリポ内の正本として、調査結果・提案する段・判断が要ることを置く。

## 0. 決まったこと (2026-12-13・14)

1. **Portus と Lorica は各サービスが必要に応じて使う。** Ostiarius では:
   - Lorica: 全ビルド単位に `lorica_harden_target` を掛ける (Lapilli 経由で取得。段0から適用済み)。
   - Portus (`cpp/`): **HTTP / HTTPS の待受は Portus を使う** (2026-12-14 決定、下の 4)。`wss://` のクライアント
     (`Sec-WebSocket-Protocol` 付き) も **Portus の WebSocket クライアントに wss を足して使う** (下の 9)。
2. **UI は作らない。** Os (と Gn) は C++ 移行で UI を使わなかったので、UI の作り直し・UI 基盤の導入はしない。
   kiosk・モバイルチェックインの既存画面 (HTML とブラウザ JS) は手を入れずにファイルへ出して配信するだけにする (段4)。
   この理解で合っていることを利用者に確認済み (2026-12-14)。
3. 移行作業はこの計画のまま続ける。
4. **HTTPS の待受は Portus でカバーし、それを使う** (2026-12-14)。Portus に TLS の待受を足した
   (LUDIARS/Portus#7: `TlsServerContext::from_pem` と `HttpServerOptions::tls`)。Ostiarius の HTTP サーバーは
   Lapilli `net` ではなく Portus の `HttpServer` にする (段4)。
5. **QR コードは自前で書く** (2026-12-14)。外部のエンコーダは取らない。PNG も自前 (無圧縮 deflate + CRC32 / Adler-32)。
6. **arm64 (Raspberry Pi) は CI で保証しない** (2026-12-14)。CI は Windows (MSVC) と Linux (x64) のまま。
7. **ACME の CLI も C++ に移す** (2026-12-14)。`npm run tls:issue|renew` を `ostiarius-native tls issue|renew` に置き換え、
   Node 版の退役 (段8) で Node を残さない。中身は §4 のギャップ表と段6。
8. **切り替え時の catalog は Excubitor の形式に揃える** (2026-12-14)。Ostiarius 側で独自の書き方は作らない。
   Excubitor のスキーマ (`runtime`: docker-compose / docker / node / python / dev-process-md / app / android) には
   常駐する実行ファイルのサーバーを表すものがまだ無い (`app` は port を持たない利用者起動のアプリ向け)。
   段7の前に Excubitor 側の書き方を確かめ、無ければ Excubitor 側に足してもらってから合わせる。
   → Excubitor に `runtime: native` (`exec` と `exec_args` を shell なしで直接起動) が入った (2026-12-14、#303)。案は `docs/native-switch/catalog.patch`。
9. **Cernere への `wss://` は Portus で持つ** (2026-12-14)。Portus の WebSocket クライアント (`ws/client.cpp`) に
   TLS (クライアント側) と `Sec-WebSocket-Protocol` を足し、Ostiarius はそれを使う (段5)。HTTPS の待受 (4) と同じ流儀。

## 1. 結論

- **移せる。** Node 版の中核 (HTTP・SQLite・Ed25519・AES-GCM・外部 HTTP) は Lapilli native
  (`f4aa7d5`、Discutere / Excubitor と同じ固定先) と OpenSSL 3・SQLite でほぼ置き換えられる。
- **Lapilli に無いものが 5 つある** (§4)。中でも **WebAuthn assertion の検証** (CBOR / COSE /
  authenticatorData / clientDataJSON) は Ostiarius の本人確認の芯で、`@simplewebauthn/server` の
  置き換えを自前で書く必要がある。ここが最大のリスクで、Node 版から取った正解との突き合わせを必須にする。
- **段0 (土台と物差し) はこの PR で入れた。** `native/` が Linux でビルドでき、C++ の attestation 署名が
  Node 版 `signAttestation` の token と**バイト単位で一致**することを ctest で確かめた (§6)。
- 顔推論 (`face-sidecar/`、Python) は C++ にしない (§3)。ACME の CLI は C++ に移す (§0-7)。

## 2. 現状の棚卸し

`server/` は TypeScript 約 9,100 行 (テスト 39 ファイル・約 4,600 行)。Hono + `@hono/node-server` +
better-sqlite3 13.0.3 + tsx。

| 群 | 主なファイル | 依存 | C++ での置き換え | 難しさ |
|---|---|---|---|---|
| 起動・設定 | `index.ts` `config.ts` `facility-id.ts` `lan-https-port.ts` `tls-config.ts` | `process.env`、`node:https` | `lapilli::http::Server`、env 読み | 中 (TLS 待受は §4) |
| 署名 | `attestation.ts` `attestation-key.ts` `location-statement.ts` `venue-registration/attestation.ts` | `node:crypto` (Ed25519) | OpenSSL EVP (段0で attestation は済み) | 低 |
| WebAuthn | `passkey-checkin.ts` `challenge-store.ts` | `@simplewebauthn/server` | **自前** (CBOR・COSE・OpenSSL 検証) | **高** |
| DB | `db.ts` (7 表: credentials / verification_events / outbox / sync_state / face_templates / face_photos / face_consents_copy) | better-sqlite3 | SQLite 3.53.4 (better-sqlite3 同梱と同じ実体) | 中 (量) |
| 顔データの正本 | `face/local-key.ts` `local-store.ts` `backup.ts` `revocation-sync.ts` `template-roster.ts` `matcher.ts` | AES-256-GCM、`fs` | OpenSSL EVP、Lapilli fs | 中 (鍵ファイル・封緘 blob の形を変えない) |
| 顔の照合フロー | `face/verification-flow.ts` `sidecar-client.ts` `challenge.ts` `enrollment-session.ts` `staff-session.ts` `review-*.ts` | fetch (localhost sidecar) | `lapilli::http::fetch` (loopback 許可) | 中 |
| HTTP の守り | `http-security/*` (host / origin 許可、nonce、rate limit、security headers、PNA、transport 判定) | Hono middleware | ルーター前段の関数 | 中 (挙動を弱めない) |
| 経路 | `routes/*.ts` (40 余りの経路) | Hono、`hono/cookie` `hono/cors` `hono/body-limit` | Portus の表駆動 `Router` と `HttpServer` (§0-4) | 中 (量) |
| 画面 | `routes/kiosk*.ts` `routes/mobile-checkin.ts` (HTML とブラウザ JS を TS 文字列で持つ) | — | UI は作らない (§0)。既存の HTML / JS をそのまま `native/web/` のファイルに出して配信するだけ | 低 |
| QR | `routes/kiosk.ts` (SVG)、`mobile-checkin.ts` (PNG) | `qrcode` | **自前** (§4) | 低〜中 |
| 外部 HTTP | `cernere-sync.ts` `cernere-service-token.ts` `cernere-attestation-submit.ts` `aedilis-register.ts` `attendance-delivery.ts` `face/aedilis-outbox.ts` `face/cernere-consent-client.ts` `onsite-mfa/cernere-submit.ts` `venue-registration/cernere-submit.ts` `vendor/cernere-composite/*` | fetch、multipart | `lapilli::http::fetch` (multipart あり) | 中 |
| WebSocket | `vantan-user-client.ts` (Cernere `/ws/project`、`Sec-WebSocket-Protocol: bearer, <JWT>`) | Node の WebSocket | **自前** (Beast websocket、§4) | 中 |
| LAN | `lan-route.ts` (UDP で既定経路の自 IP)、`lan-dns/*` (Cloudflare API で A レコード)、`cocoiru-lan.ts` `loopback.ts` | `node:dgram` `node:os` | Asio UDP、`getifaddrs` / `GetAdaptersAddresses` | 中 (Windows と Linux の両方) |
| ACME | `acme/*` (DNS-01、Cloudflare、Excubitor Vault トークン) | `acme-client` `node:dns/promises` | **自前** (§0-7、§4) | 中 |
| 契約 | `contract-runtime.ts` + `contracts/*.contract.ts` (28 件、Augur observe) | Augur | Discutere の `native/augur.contracts.json` 形式で C++ 側に置き直す | 中 |

## 3. 移さないもの

| もの | 理由 |
|---|---|
| `face-sidecar/` (Python、ONNX 推論・生体性確認) | すでに別プロセス (localhost HTTP、`spec/interface/face-sidecar.md`)。C++ 本体からも同じ契約で呼ぶ |
| Augur の TS 契約ランタイム | C++ 側は Discutere 形式の契約ヘッダに置き直す。TS の `contracts/` は Node 版の退役と一緒に消す |

## 4. Lapilli に無いもの (ギャップ)

| 足りないもの | Ostiarius での用途 | 方針 |
|---|---|---|
| **WebAuthn 検証** (CBOR デコーダ、COSE_Key → EVP_PKEY、authenticatorData、clientDataJSON) | `/checkin/*` `/identity/passkey/*` `/kiosk/mfa/:id/passkey/*` | `native/src/webauthn/` に自前で書く。対応アルゴリズムは Cernere の登録設定から **ES256 (-7)・RS256 (-257)・EdDSA (-8)** (`passkey-recovery-handler.ts` は -7/-257、他は simplewebauthn 既定の -8/-7/-257)。CBOR は上限つき (Lorica の budget) の最小実装。正解は Node 版の `test/webauthn-soft-authenticator.ts` で作った assertion と simplewebauthn の判定を fixture に固定する |
| **HTTPS の待受** | `OSTIARIUS_TLS_MODE=required` の LAN HTTPS リスナー (`index.ts`) | **Portus に足した** (LUDIARS/Portus#7)。HTTP サーバーごと Portus の `HttpServer` を使う (§0-4)。取り込み方は下の「Portus の取り込み」 |
| **WebSocket クライアント (wss)** | `vantan-user-client.ts` (Cernere `/ws/project`) | **Portus に足す** (§0-9)。Portus の `ws/client.cpp` に TLS クライアント (OpenSSL、サーバー証明書とホスト名の検証) と `Sec-WebSocket-Protocol` を足す。Portus 側の PR で入れてから段5で使う |
| **ACME クライアント** | `acme/*` (`tls:issue` / `tls:renew`) | **自前** (§0-7、`native/src/acme/`)。RFC 8555 の JWS (`jwk` / `kid`)・nonce・order / authorization / finalize・証明書の取得、CSR は OpenSSL の `X509_REQ`、DNS-01 の TXT は Cloudflare API (Portus の HTTP クライアント)。アカウント鍵は Node 版と同じ RSA 2048 を作り、Node 版が作った鍵 (RSA・ECDSA P-256 / 384 / 521) もそのまま使う。伝播待ちは権威サーバーを名指しで聞く必要があり、OS のリゾルバでは Windows と Linux で作りが分かれるので、小さな DNS クライアントを自前で持つ (`net/dns_client`)。正解は Let's Encrypt の staging ではなく、Node 版の `acme-client` と同じ要求を出すことを偽 ACME サーバー相手に確かめる (`scripts/native/acme-parity/`) |
| **QR エンコーダと PNG** | kiosk の SVG、Wi-Fi QR の PNG | **自前で書く** (§0-5)。`qrcode` (npm) と同じ版・誤り訂正レベル・マスクを選び、Node 版の出力 (SVG 文字列・PNG のバイト列) と突き合わせる。PNG は無圧縮 deflate (stored block) + CRC32 / Adler-32 (zlib 不要) |
| **AES-256-GCM・Ed25519・X.509** | 顔データの封緘、attestation、TLS 証明書の検査 | Lapilli `crypto` は hash / HMAC / 乱数 / base64 だけ。OpenSSL EVP を Ostiarius 側で直接使う (段0の attestation と同じ) |

### Portus の取り込み

- commit (`47a523a`) を FetchContent で固定取得し、`cpp/` だけを組む。Portus が `find_package(Lorica 0.1 CONFIG)` で探す Lorica は、
  Lapilli が取り込んだもの (`cab4f12`) へ redirect で向ける (SQLite と同じやり方)。Lapilli の `net` (Boost) は使わない。
- Portus は独自の `portus::Json` を持つ。Ostiarius の応答は `lapilli::Json` (nlohmann、JS 互換の文字列化) で組み立て、
  本文の文字列にしてから `portus::Reply` へ渡す (`server/portus_server.cpp` だけが境目)。

### 段1で決めた Node 版との差 (許可・拒否の結果は変えない)

- Host ヘッダは Node (node:http) と同じく 1 バイト = 1 文字 (latin1) として読む。名前の小文字化は
  `toLowerCase` のうち latin1 に落ちる文字 (ASCII・À–Þ・Ÿ・ẞ・K (U+212A)・Å (U+212B)) だけを再現する。
  許可する名前と一致しうるのはそれだけなので、許可・拒否は Node 版と同じ。
- URL の解析は Lapilli の WHATWG サブセット (`lapilli::url`)。非 ASCII のホスト名 (IDNA) は punycode に
  変換せず不正として扱う。`CERNERE_*_URL`・`OSTIARIUS_PWA_ORIGIN`・CORS 許可リストに国際化ドメインを
  書くと、Node 版は起動し C++ 版は設定エラーで止まる (安全側)。
- Windows の環境変数・起動の引数・インタフェースの名前は UTF-16 で読み、`native/src/text/wide_text.hpp` だけで UTF-8 にする。
  壊れた並びは Node 版と同じく U+FFFD になる。
- 数値の設定 (`OSTIARIUS_PORT` など) は Node 版と同じく `Number(text)` の結果 (NaN もありうる) を持ち、
  検査は使う側に任せる。`requireEnv` の失敗は `MissingEnvError` (main が文言を出して終了コード 1)。

### 段2で決めた Node 版との差 (読み書きするデータは変えない)

- バックアップの複製は SQLite の `VACUUM INTO` (Lapilli の SQLite ラッパーにオンラインバックアップ API が無いため)。
  Node 版 (better-sqlite3 の `backup`) と同じく WAL 中でも整合した断面を書き、出来るのはどちらでも開ける普通の DB。
  ページの並びは Node 版と違いうるが、表の中身は同じ (往復の dump で確かめている)。
- 日次の起動 (`startFaceBackup` の timer) と Cernere からの取得 (`pullFaceRevocations` / `pullFaceConsents` の HTTP) は
  それぞれ段4・段5。段2はその中で呼ぶ適用部分 (`to_face_revocation` `to_face_consent` `apply_face_revocations`
  `apply_face_consents` `revocation_since`) まで。
- `Store` は接続 1 本を mutex で守り、時刻 (`Date.now()`) を差し替えられる関数として持つ (往復テストで固定する)。

### 段3で決めた Node 版との差 (受けてよいものを増やす向きの差は無い)

- 受ける鍵は ES256 (EC2 / P-256 / -7)・RS256 (RSA / -257)・EdDSA (OKP / Ed25519 / -8) の組だけ。simplewebauthn は
  P-384 や RSA-PSS、`alg` と鍵の種類が食い違う組も受けるが、Cernere の登録設定はどれも作らない。
- ECDSA 署名は DER だけを受ける (OpenSSL の検査)。simplewebauthn は BER として読むので、後ろに余りがある署名や
  長さを長い形で書いた署名も受ける。認証器は DER で返す決まり (WebAuthn §6.5.5)。
- CBOR に上限を置いた (64 KiB・4096 項目・深さ 16)。Node 版には無い。
- `clientDataJSON` が文字列でない要求は 400 (`clientDataJSON invalid`)。Node 版は数の配列だけ読めてしまい 401 になる。どちらも拒否。
- signCount が保存値から進んでいない assertion は 401 `assertion_failed`。Node 版の `updateCounter` には「警告して続ける」枝が
  あるが、その前に simplewebauthn が拒否するので通らない。C++ 版にはその枝を置いていない (両方 0 の passkey は受ける)。
- base64url の中の U+0100 以上の文字は読み飛ばす (Node 22.24・24.24 と同じ)。CI の Node 24.14.1 は下位 8 bit の文字として
  読むので、fixture ではこの入力の `Buffer.from` の答えを比べない (`node: null`)。正しい要求には現れない文字。
- CBOR の NaN は余りの bit を落として読む。Node では、読んで書き戻したときの bit が最適化の具合で変わる (値としての意味は無い)。

### 段4で決めた Node 版との差 (応答の中身は変えない)

- **実行権 (`server::Turn`)**: Node 版は 1 スレッドなので `await` の間以外は割り込まれない。C++ 版はハンドラと定期処理が
  1 つの実行権を持って動き、外部への HTTP を待つ間だけ手放す。セッション・nonce・処理中の印の順序は Node 版と同じになる。
- 守り (Host・Origin・レート制限・機微経路・nonce) は Portus の `admit` でヘッダ部だけを見て決め、断る要求の本文は読まない。
- 本文に上限を置いた: 既定 1 MiB、顔のフレーム 8 MiB、写真 32 MiB (超えたら 413 `payload_too_large`)。Node 版は
  スマホ近接 (32 KiB) と Cocoiru (4 KiB) のほかは上限が無い。長さの分からない本文 (chunked) は Portus が 411 で断る。
- 要求行: 許可外の Host のうち URL として読めないものは Node 版が 400、C++ 版は 421。`GET http://…` の形と非 ASCII は 400。
  400 と 413 にも防御ヘッダを付ける。応答には Portus の `x-request-id` が増える。
- 外部への HTTP はリダイレクトに従わない (Node 版の `fetch` は従う経路がある。相手は設定した API だけ)。
- Wi-Fi QR の PNG は圧縮しない 1 bit グレースケール。バイト列は違うが画素は同じ。
- face-sidecar の応答で、数や真偽の型が違う項目は最も弱い値 (liveness 0・静止していない) として扱う。Node 版は型を見ない。
- 経路表に無い `/kiosk/mfa/*` と Cocoiru の経路への別メソッドは、中身の判定より先に 404 になる (Node 版は 401 や 403 のことがある)。
- 照合の流れ・職員セッション・登録セッション・nonce の台帳は、期限の切れたものを新しく作るときに片付ける。外から見える答えは同じ。
- Cernere との同期の間隔は 1 秒を下限にする。

### 段5で決めた Node 版との差

- 学生プロフィールの WebSocket と Aedilis への自己登録は、それぞれ専用のスレッドが持つ。要求の側は実行権を手放して答えを待つ。
- 顔データのバックアップは `VACUUM INTO` を別の接続で行い、書き出しの間も要求に答える。複製先を作れないときは警告して次の日にまた試す
  (Node 版はそこでプロセスが終わる)。
- WebSocket がつながらなかったときのログは 1 行。Node 版は同じ失敗を「再接続失敗」と「切断 (code=1006)」の 2 行で出す。

### 段6で決めた Node 版との差

- ACME の `User-Agent` は `ostiarius-native`。authorization が複数あるときは 1 つずつ読む (この CLI の order は常に 1 つ)。
- DNS の問い合わせは 1 回 3 秒、サーバーを 3 巡まで (Node 版は c-ares の既定)。CNAME は 10 段まで。
- ACME の失敗の理由が文字列でないときは、その JSON を出す (Node 版は別の例外になる)。
- 引数なしの `tls` は C++ 版のコマンド名で使い方を出す。

## 5. 変えない外部契約

- HTTP: 経路・メソッド・JSON の形とキー順・状態コード・Cookie 名と属性・security headers・CORS。
  ポート `17590` (`OSTIARIUS_PORT`) と LAN HTTPS の別ポート。
- attestation: `base64url(JSON) + "." + base64url(Ed25519 署名)`、キー順
  `sub, placeId, lanId, nonce, issuedAt, method, assurance, purpose` (CONTRACTS §1)。位置の宣言・会場登録の形も同じ。
- 鍵: `OSTIARIUS_PRIVATE_KEY` (PKCS#8 PEM) / `OSTIARIUS_KEY_PATH`、公開鍵は SPKI PEM。
- データ: `OSTIARIUS_DATA` の SQLite (7 表のスキーマ)、`face-keys.json` (`{version:1, keys:[…]}`、0600)、
  封緘 blob (`nonce 12 byte ‖ 暗号文 ‖ tag 16 byte`)、バックアップの世代と置き場。**移行で再 enroll を起こさない**。
- 環境変数 (README の config 表と catalog の `required_env`)、起動ログの `key source=` などの運用者向け文言。
- 外部サービスへの要求: Cernere (passkey export・service token・WS・同意/失効・MFA 送信)、Aedilis (自己登録・outbox)、
  face-sidecar (`/v1/*`)、Cloudflare (LAN DNS)。

## 6. 段と完了条件 (提案)

Node 版は最終段まで消さない。各段は別 PR。Excubitor と同じく「Node 版から取った正解と一致」を完了条件にする。

| 段 | 中身 | 完了条件 | 状態 |
|---|---|---|---|
| 0 土台と物差し | `native/` (CMake・C++20・Lapilli `f4aa7d5`・OpenSSL・SQLite 3.53.4)、`ostiarius-native version`、attestation の署名・検証、fixture 生成 `scripts/native/make-fixtures.ts`、CI `native.yml` | Linux でビルド・ctest 緑、Node 版と token が一致 | **済 (この PR)**。Linux (GCC 13・OpenSSL 3.0.13) で確認。Windows は CI で確認する |
| 1 純粋ロジック | 位置の宣言・会場登録 attestation・purpose guard、`http-security/*` の判定関数、`config`・`facility-id`・`facility-location`・`tls-config`・`lan-https-port` | 各 TS テストを ctest に移して緑、Augur 契約の対象関数を C++ 契約に置き直す | **判定関数は済**: 位置の宣言・会場登録・purpose guard・施設 ID・会場位置 (`stage1_test`、79 件)、`http-security/*` の判定 (Host / Origin 許可リスト・レート制限・nonce・防御ヘッダ・転送路・経路表、`http_security_test`、261 件)、`config`・`tls-config`・`lan-https-port` (`config_test`、68 件)。いずれも Node 版の関数から作った答えと一致。middleware としての組み込みは段4 (Portus)。**Augur 契約も済**: 移した関数に当たる 14 件 (C-7・10・11・15〜20・22〜24・27・28) を Discutere と同じ形 (`native/augur.contracts.json`、述語ヘッダ `native/src/contracts/*.hpp`、`augur inject apply` で本体を包む) に置き直し、ctest `contracts` で単体テストの全入力 238 回が違反ゼロ・全契約を観測することを確かめる。残りの 14 件は対象の関数を移す段で置き直す (C-1〜6 は段2 で済、C-9・12〜14・21・25・26 は段4、C-8 は段6 で済。28 件すべて) |
| 2 DB と顔データの正本 | SQLite の 7 表、`face/local-key` `local-store` `backup` `revocation-sync` `template-roster` | **Node 版が作った DB と `face-keys.json` を C++ が読み、C++ が書いたものを Node 版が読める** (往復)。封緘 blob の互換 | **済**: `native/src/store/` (7 表・旧スキーマの移行・roles 列の追加を含む全関数)、`native/src/face/` (`local_key` `local_store` `backup`、roster・照合・連続一致・同意判定・失効と同意の適用)。物差しは `scripts/native/stage2-roundtrip.ts` の同じシナリオ (鍵の世代交代・生成鍵の書き戻し・過去鍵の行・失効・撤回・outbox・passkey・バックアップのローテート) を両方で書き、スキーマ文・全表の型付きの値・開いた平文の SHA-256・roster と照合スコア・バックアップの中身を正規形 JSON に落として比べる。Node が書いたものを C++ が読む / C++ が書いたものを C++ が読む (ctest `stage2`)、C++ が書いたものを Node が読む (CI `native.yml`) の 3 通りがすべて同じ JSON。変異 5 件 (撤回 0 の扱い・counter の後退防止・outbox の待ち上限・照合失敗の匿名化・バックアップ名) はすべてテストが落とす。**契約 C-1〜6 も C++ に置き直し**、ctest `contracts` で 20 件すべて観測・違反ゼロ (写真を テンプレート鍵で封緘する変異で C-5 が違反を出す) |
| 3 WebAuthn | `native/src/webauthn/` (CBOR・COSE・assertion 検証)、challenge ストア | soft authenticator で作った成功・失敗の全パターン (rpIdHash 違い・origin 違い・UP/UV・counter 後退・署名改ざん・3 アルゴリズム) で simplewebauthn と同じ判定。fuzz の入口 | **済**: `native/src/webauthn/` (`cbor` `cose` `authenticator_data` `assertion` `base64`) と、begin / finish の本体 `native/src/checkin/passkey_checkin` (HTTP に触れず、状態コードと JSON を返す。経路は段4)。challenge ストアは段1で移植済み。物差しは `scripts/native/webauthn-fixtures.ts` が Node 版に出させた答え約 900 件 (3 アルゴリズム × 成功・失敗、拒否の理由も比べる。`/checkin/finish` の応答・counter・challenge の消費・監査イベント、`/checkin/begin` の応答)。CI は fixture を Node 版へ掛け直し、さらに乱数の入力 6 万件で比べる。fuzz の入口は `native/fuzz/` (ctest `webauthn_fuzz_smoke` が短く回す)。Augur 契約の対象は無い |
| 4 HTTP サーバーと経路 | Portus の `HttpServer` (§0-4)、ルーター・守り・全経路・画面の `native/web/` 化・QR (自前) | 経路ごとに Node 版と応答が一致 (ダンプ比較、時刻と乱数を除く)。`test/*.test.ts` の HTTP 観点を移す | **済**: Portus の取り込み、`native/src/server/` (守り・経路表・起動と停止・定期処理)、Node 版の全経路 (出席・passkey・kiosk 画面・スマホ近接・簡易チェックイン・health・位置・公開鍵・顔照合・職員・登録・審査・写真・現地確認 MFA・会場登録・自動チェックイン・Cocoiru)、LAN URL の検出 (`net/`)、QR (`qr/`)。段5 のうち経路から呼ぶもの (service token・同意・face-sidecar・attestation の送信・composite・outbox・passkey と失効の同期) もここで移した。契約 C-9・12〜14・21・25・26。物差しは `scripts/native/parity/`: Node 版と C++ 版を同じ設定・同じ DB で並べて起動し、同じ手順の要求への応答 (状態・ヘッダ・JSON のキー順)・外部への要求・DB の行を比べる (HTTP・HTTPS・LAN の端末・会場の口・中継ヘッダ・不正な入力)。期限・同時の要求・サブネットの判定は `identity_test` |
| 5 外部連携 | Cernere sync / service token / 同意 / MFA 送信 / composite upload、Aedilis 自己登録・outbox、face-sidecar クライアント、vantan WS | 偽サーバー相手の黒箱テスト、再試行・失敗時の縮退が Node 版と同じ | **済**: 経路から呼ぶもの (service token・同意・face-sidecar・attestation の送信・composite・outbox・同期) は段4 で移した。ここで学生プロフィールの WS (`cernere/profile_client`)・Aedilis の自己登録 (`checkin/gateway_registration`)・顔データの定期バックアップ・起動ログを足した。並走の比較は `scripts/native/parity/scenarios-external.ts` (偽の Cernere の WebSocket を含む。定期の同期・再送・自己登録のやり直し・切断と再接続・時間切れ) |
| 6 LAN と TLS | LAN HTTPS 待受 (Portus の `tls`)、`lan-route` (UDP)、`lan-dns` (Cloudflare)、Cocoiru LAN 判定、ACME CLI (`ostiarius-native tls issue|renew`、§0-7) | Windows と Linux の会場端末で LAN URL 検出が一致、TLS 必須時に平文へ落ちない、偽 ACME サーバー相手に Node 版と同じ要求列で証明書を取れる | **済**: LAN HTTPS・LAN URL の検出・Cocoiru の会場判定は段4 で移した。ここで `native/src/lan_dns/` (起動時の A レコードの更新)、`native/src/acme/` と `net/dns_client` (`ostiarius-native tls issue\|renew`)、契約 C-8 を足した。物差しは `scripts/native/acme-parity/`: 偽の ACME サーバー (JWS の署名・nonce・CSR を開いて確かめる)・Cloudflare・Excubitor・DNS に両方の版を向け、要求の列・DNS の照会・待ち時間・結果の文言・書き出したファイルを比べる (約 120 手順、Windows と Linux の CI)。本物の Let's Encrypt と Cloudflare には当てていない |
| 7 切り替え | catalog の `ostiarius` を C++ の実行ファイルへ (Excubitor の形式に揃える、§0-8)、会場で並走 | 会場 1 か所で 1 週間エラーなし、Aedilis / Cernere 側の検証失敗ゼロ | **準備は済**: 配る一式 (CI)、同じデータで Node → C++ → Node と入れ替える通し稽古、起動設定の案、手順書 `docs/native-switch.md`。切り替えは利用者の指示待ち |
| 8 Node 版の退役 | `server/` の撤去 (face-sidecar 起動スクリプトは残す。ACME CLI も C++ に移っているので Node は残さない)、`package.json` の整理 | — | 未着手 |

## 7. 判断が要ること

決まったもの (§0): 段の順番と範囲 (この計画のまま)、HTTPS の待受 (Portus)、QR (自前)、arm64 の CI (保証しない)、
ACME CLI (C++ に移す)、catalog (Excubitor に揃える)、`wss://` (Portus)、UI (作らない・既存画面をそのまま配信)。

いま残っているのは、切り替える日と PC を利用者が決めること (`docs/native-switch.md` §1)。

## 8. 運用の決まり (Excubitor と同じ)

- C++ の契約ランタイム (`native/src/contracts/contract_runtime.hpp`) は Augur のテンプレートの写し。手で直さず
  `augur contracts runtime sync --project native` で揃える。契約の注入・除去は `augur inject apply|remove --project native --rule contract-wrap`。
- 段1で見つけた TS 側の契約の誤り: C-16 (`contracts/is-allowed-host.contract.ts`) が追加の待受 port を見ておらず、
  LAN HTTPS の port への正しい要求を違反として記録していた。C++ 版と一緒に直した。

- C++ に移した部分の Node 側を変えるときは、同じ PR で C++ 側か fixture も直す。
- fixture の鍵・秘密値はテスト専用の使い捨て (`native/tests/fixtures/attestation.json` の鍵は生成のたびに変わる)。
- 動いている会場の Ostiarius の差し替えは利用者の指示があるまで行わない。
