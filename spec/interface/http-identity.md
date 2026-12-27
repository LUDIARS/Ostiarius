# interface: `/identity/*` HTTP エンドポイント (本人確認ゲート)

[http-checkin.md](http-checkin.md) に追加する接点。listen / CORS は同じ。
`/kiosk` とセッション管理・登録 QR は **同一ホストのブラウザ** から使う前提で、
LAN 内の他端末から叩かれないよう `X-Ostiarius-Kiosk: {OSTIARIUS_KIOSK_TOKEN}` ヘッダ、
または `/kiosk` で交換した短命 HttpOnly cookie を要求する。共有 token は QR・HTML・内部 URL
には載せない。生徒端末が assertion を返す `/identity/passkey/begin|finish` だけは WebAuthn
assertion 自体を認証境界とする公開 API で、kiosk token を要求しない。

## セッション

### `POST /identity/session`
- req: `{ purpose: 'verify' | 'enroll' }`
- res 200: `{ sessionId, expiresAt }` (TTL 60s、フレーム/操作ごとに延長)

### `GET /identity/session/:id`
- res 200: `{ state, method?, result?, fallback?: { passkeyQrUrl?, deviceLinkQrUrl? } }`
  - `state`: `idle | scanning | challenging | issued | fallback | expired`
  - kiosk はこれをポーリング (1s) してパスキー完了なども反映

## 顔認証

### `POST /identity/face/frame`
- req: `multipart/form-data` `sessionId`, `frame` (JPEG ≤ 200KB)
- res 200:
  ```jsonc
  { "state": "scanning" | "challenging" | "issued" | "fallback",
    "hint": "no_face" | "too_small" | "turn_to_camera" | "hold_still" | "spoof_retry" | "no_match" | "ambiguous" | null,
    "challenge": { "kind": "blink" | "turn_left" | "turn_right" | "nod", "deadline": 1723800000000 } | null,
    "result": { "subjectHint": "K.M. / 42", "assurance": "high" } | null }
  ```
- res 409 `{ error: 'face_disabled' }` (sidecar 未設定)、410 `{ error: 'session_expired' }`。
- issued 時、attestation は返さない (kiosk には不要。Ostiarius が Aedilis へ送る)。
  デバッグ用に `?includeAttestation=1` + kiosk token で返せる。

## パスキー (kiosk 導線)

### `POST /identity/passkey/begin` / `POST /identity/passkey/finish`
- 既存 `/checkin/begin|finish` と同一仕様 ([http-checkin.md](http-checkin.md))。差分:
  - begin req: `{ sessionId? }` — kiosk セッションに紐づける (任意)。生徒端末 PWA からは省略可。
  - 指定した `sessionId` が無い/失効済みなら 410。通常チェックインとして黙って続行しない。
  - finish res: `{ ok, attestation, method: 'passkey', assurance: 'medium' }`
  - 紐づいたセッションがあれば `state=issued` に遷移。

### `GET /identity/passkey/register-hint`
- res 200: `{ registerUrl: "{CERNERE_FRONTEND_URL}/profile#passkey", qrSvg }` — 生徒が自分のスマホで
  Cernere にログインしてパスキーを追加するための QR。Ostiarius は Cernere API を呼ばず、生徒の
  bearer も扱わない ([../feature/passkey-fallback.md](../feature/passkey-fallback.md) §1)。
  env `CERNERE_FRONTEND_URL` (未設定なら `CERNERE_BASE_URL`)。

## 登録

すべての `/identity/enroll/*` 操作は `X-Ostiarius-Staff: {staffSession}` を必須とし、
`enrollId` を開始した職員セッションだけが同意・撮影・確定・中断できる。登録セッションは 10 分で失効する。

### `POST /identity/enroll/start`
- req: `{ studentAuthCode }`
- 処理: 先行する職員 passkey 検証で発行された staffSession を検証 → 生徒 authCode を Cernere で交換して userId 確定 →
  同意ポリシーを返す
- res 200: `{ enrollId, student: { userId, hint }, consent: { policyVersion, text } , shots: { required: 6 } }`
- `consent` は Cernere が配る今の版と文面。取れなければ 503 `consent_policy_unavailable` (`POST /identity/review/reenroll/start` も同じ)。

### `POST /identity/enroll/consent`
- req: `{ enrollId, accepted: true }` → 始めたときに示した版で、Cernere に同意を先行記録 (`POST /api/identity/face-consent`)
- 示した版が Cernere の今の版でなくなっていたら 409 `consent_policy_changed`。登録は取りやめになるので、`start` からやり直す。
- res 200: `{ ok: true, policyVersion }` — 記録した版 (= 始めたときに示した版)。
  同意の写しを Ostiarius にも保存し、照合可否 (未撤回・365 日以内) を Cernere 不通時にも判定する。

### `POST /identity/enroll/frame`
- req: multipart `enrollId`, `frame`, `pose` (`front|left|right|up|glasses|noglasses`)
- res 200: `{ accepted: bool, hint, shotsDone, shotsRequired, warning?: 'duplicate_of_other_user' }`

### `POST /identity/enroll/photo`
- req: multipart `enrollId`, `photo` (JPEG/PNG/WebP ≤ 2MB)。**LAN 内 + 職員セッション必須**。
- 処理: 写真を封緘保存し、ローカル sidecar で抽出した 512d を `state='pending'` で保管する。
  顔を検出できなければ写真もテンプレートも保存しない (422 `no_face_in_photo`)。
- res 200: `{ ok: true, state: 'pending', version }`。同意前は 409、LAN 外は 403 `lan_only`。

### `POST /identity/enroll/commit`
- 平均テンプレート → **ローカル正本へ封緘保存** (`state='active'`)。Cernere へは送らない。
- res 200: `{ ok: true, version }`

### `DELETE /identity/enroll/:enrollId` — 中断 (メモリ上のショットを破棄)

### `DELETE /identity/enroll/registration/:userId`
- kiosk 上での本人による登録削除 (職員立会い)。**LAN 内 + 職員セッション必須**。
- テンプレート・写真・同意の写しを即時に物理削除し、Cernere への同意撤回は outbox で再送する。
- res 200: `{ ok: true, removed: { templates, photos, consents } }`、無ければ 404。

## 職員 override

### `POST /identity/staff/begin` / `POST /identity/staff/finish`
- passkey と同じだが `roles` に `OSTIARIUS_STAFF_ROLES` を含む credential のみ受理。
- finish res: `{ ok, staffSession }` (TTL 10 分、`X-Ostiarius-Staff` ヘッダで以降の職員操作に付ける)

### `GET /identity/staff/roster?q=`
- 名簿検索 (Cernere `GET /api/identity/roster?facilityId=` のキャッシュ、userId + 弱識別のみ)

### `POST /identity/staff/override`
- req: `{ subjectUserId, reasonCode: 'camera_down' | 'face_reject' | 'no_device' | 'other', reasonText? }`
- res 200: `{ ok, method: 'staff_override' }` (attestation は Aedilis へ送信)。日次上限超過 429。

## 顔写真 (職員向け)

### `GET /identity/face-photo/:userId`
- **LAN 内 + 職員セッション (`X-Ostiarius-Staff`) 必須。** 施設外 (Cloudflare Tunnel 等) へ公開しない。
- 応答は画像バイナリ + `Cache-Control: private, no-store`。取得は 1 件ずつ (一括の口は作らない)。
- 誰がどの生徒の写真を見たかを監査ログ (`kind='photo_view'`) に残す。kiosk 待機画面には出さない。
- 404 `photo_not_found` / 401 `staff_unauthorized` / 403 `lan_only`。

## 管理

### `POST /identity/admin/sync` — 失効指示・同意の即時 pull (職員セッション必須)
### `GET /api/health` — 既存に `faceTemplates` (active) / `facePending` / `sidecar: { ok, modelId }` / `outbox` 件数を追加

## 現地確認 MFA (onsite factor)

詳細は [../feature/onsite-mfa-factor.md](../feature/onsite-mfa-factor.md) §2.1.1。

### `POST /api/mfa/onsite/sessions` — 利用者端末から (施設 LAN のみ、CORS は Cernere の公開 origin のみ)
- req: `{ nonce }` (Cernere が発行した 32 byte base64url)
- res 202: `{ sessionId, expiresAt }` (5 分) / 409 `{ error: "kiosk_busy" }` / 403 `{ error: "lan_required" }` / 400 `{ error: "bad_request" }`

### `GET /api/mfa/onsite/sessions/:sessionId` — 端末表示用 (施設 LAN のみ)
- res 200: `{ state: "waiting" | "submitted" | "rejected" | "expired", error? }` / 404 `{ error: "session_not_found" }`

### `GET /kiosk/mfa/current` — kiosk 画面の確認待ち (kiosk 認可)
- res 200: `{ session: { sessionId, expiresAt } | null }`

### `POST /kiosk/mfa/:sessionId/face/frame` (kiosk 認可)
- req: `multipart/form-data` `identitySessionId` (`POST /identity/session` で作る), `frame`
- res 200: `/identity/face/frame` と同じ形。issued のときだけ `mfa: { state, error? }` を足す。user id は載せない
- res 409: `{ error: "mfa_session_closed", mfa }` (期限切れ・送信済み)

### `POST /kiosk/mfa/:sessionId/passkey/begin` / `finish` (kiosk 認可)
- begin: WebAuthn options (challenge を MFA セッションに束縛)
- finish: req `{ response }` → res 200 `{ mfa: { state, error? } }`。出席は送らない
