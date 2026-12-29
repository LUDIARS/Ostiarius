# Ostiarius — 本人確認ゲート (顔認証 + パスキー) / 会場LANチェックイン

LUDIARS の出席チェックイン基盤の「会場側」コンポーネント。会場に置く小さな
スタンドアロンサービス (Raspberry Pi / 会場 PC 等) で、**その場に本人がいる**ことを
確認して出席の証跡 (attestation) を自鍵で署名し Aedilis へ渡す。

> **役割再設計 (2026-08、Memoria #1048)**: 主経路は kiosk カメラによる **顔認証 + 生体性確認**、
> 補助経路が本人携帯端末の **パスキー** (Cernere 正本)、人手経路が職員 override。
> 設計正本は [`spec/feature/identity-verification.md`](spec/feature/identity-verification.md)、
> 生体情報の方針は [`spec/plan/biometric-data-policy.md`](spec/plan/biometric-data-policy.md)。
> **2026-09-12**: 顔テンプレート・顔写真の正本は Ostiarius ローカル (施設外へ出さない)。Cernere は同意記録と失効指示のみ
> ([`spec/plan/face-data-local-only.md`](spec/plan/face-data-local-only.md))。
> 以下は現行実装 (パスキー LAN 検証) の説明で、P1〜P3 の実装計画は `spec/tasks/idv-*.md`。
> **C++ 移行 (2026-12)**: 調査と段の計画は [`spec/plan/native-migration.md`](spec/plan/native-migration.md)、
> C++ のツリーは [`native/`](native/README.md)。Node 版 (`server/`) は最終段まで残す。

正本仕様は `Aedilis/checkin-spike/CONTRACTS.md` (§1 Attestation / §3 Ostiarius)。
スパイク `gateway-server.ts` を「本物のサービス」に昇格させたもの。

```
[PWA (Aedilis配信)] ──(LAN)──> [Ostiarius] ──attestation──> PWA ──(WAN)──> [Aedilis cloud]
        │                          ▲
        └ Cernere SSO(passkey)     └ Cernere passkey export (初回/定期 sync)
```

## なぜオフライン検証か

来場者が「いま会場にいる」ことを示すのが目的。会場 LAN にしか到達できない
ゲートウェイで passkey assertion を検証することで、自宅から偽装できないように
する。そのため Cernere に都度問い合わせず、**事前に同期した公開鍵だけ**で
assertion を検証する。

## アーキ

- Hono + @hono/node-server + better-sqlite3 + tsx (Aedilis / Bibliotheca pattern)
- `@simplewebauthn/server` で passkey assertion を検証 (Cernere と同じ使い方)
- attestation は Ed25519 署名。形式は CONTRACTS §1 / spike `shared.ts` と完全一致
  (`base64url(JSON payload) + "." + base64url(署名)`) なので Aedilis が検証できる

### ファイル構成

| パス | 役割 |
|---|---|
| `server/index.ts` | 起動 (Hono / CORS / sync 開始 / route mount / listen) |
| `server/config.ts` | env 解決 (必須は未設定で exit、port 等は default 容認) |
| `server/db.ts` | better-sqlite3 — `credentials` (公開鍵キャッシュ) と顔データの正本テーブル |
| `server/cernere-sync.ts` | Cernere passkey export + 失効指示 / 同意 pull の起動時 + 定期同期 |
| `server/face/local-key.ts` | 顔テンプレート鍵・写真鍵のホスト内生成と保管 (0600 鍵ファイル) |
| `server/face/local-store.ts` | 顔データのローカル正本の読み書き (封緘 / 開封の境界) |
| `server/face/revocation-sync.ts` | Cernere の失効指示・同意の pull と物理削除の適用 |
| `server/face/backup.ts` | 暗号化 DB の日次バックアップ (直近 7 世代) |
| `server/attestation-key.ts` | Ed25519 鍵の load/create (永続) |
| `server/attestation.ts` | attestation の sign/verify (CONTRACTS §1 と同形式) |
| `server/challenge-store.ts` | challenge の TTL 2min in-memory ストア |
| `server/passkey-checkin.ts` | `/checkin/*` と `/identity/passkey/*` 共通の WebAuthn 検証 |
| `server/kiosk-authorization.ts` | kiosk 共有トークンを短命 HttpOnly session に交換する認可境界 |
| `server/routes/identity.ts` | kiosk session / passkey 別名 / 登録QR |

## config (env)

| key | 役割 | 既定 |
|---|---|---|
| `OSTIARIUS_PORT` | listen port | `17590` |
| `OSTIARIUS_LAN_ID` | このゲートウェイの ID (attestation.lanId) | **必須** |
| `OSTIARIUS_FACILITY_ID` | 紐づく施設 = Cernere の組織 UUID (attestation.placeId)。UUID でない値は起動エラー | **必須** |
| `CERNERE_BASE_URL` | passkey export の取得元 | **必須** |
| `CERNERE_PROJECT_CLIENT_ID` / `CERNERE_PROJECT_CLIENT_SECRET` | Cernere project client credential。Excubitor が起動ごとに注入する (catalog の `cernere_launch_credentials`)。service token はここから都度取り直す | **必須** (下記の代替可) |
| `CERNERE_SERVICE_TOKEN` | 手発行の固定 service Bearer。**TTL 60 分**で失効するので運用者の一時確認用。上の client credential があれば不要 | _(空)_ |
| `OSTIARIUS_RP_ID` | WebAuthn rpID (Cernere と同 eTLD+1) | **必須** |
| `OSTIARIUS_PWA_ORIGIN` | CORS 許可 + expectedOrigin の PWA origin | **必須** |
| `CERNERE_FRONTEND_URL` | パスキー登録QRの Cernere frontend origin | `CERNERE_BASE_URL` |
| `OSTIARIUS_KIOSK_TOKEN` | `/kiosk` の共有トークン (**LAN の他端末向け**。同一ホストの kiosk ブラウザは loopback 判定で素通し) | **必須** |
| `OSTIARIUS_TLS_MODE` | `off` または `required`。本番LANは `required` | `off` |
| `OSTIARIUS_LAN_HOSTNAME` | LAN DNSでプライベートIPへ解決する証明書ホスト名 | TLS時必須 |
| `OSTIARIUS_TLS_CERTIFICATE_PEM` | 公開CAの証明書チェーンPEM | TLS時必須 |
| `OSTIARIUS_TLS_PRIVATE_KEY_PEM` | 証明書秘密鍵PEM。Infisicalのみ | TLS時必須 |
| `OSTIARIUS_PRIVATE_KEY` | Ed25519 秘密鍵 (PKCS#8 PEM)。**本番は Infisical 経由で inject** (secret) | _(空)_ |
| `OSTIARIUS_KEY_PATH` | Ed25519 秘密鍵の **dev 用** 永続ファイル (env 未設定時のみ。無ければ生成) | `data/gateway.key` |
| `AEDILIS_BASE_URL` | 公開鍵 自己登録先の Aedilis base URL (#167) | _(空=手動)_ |
| `AEDILIS_ADMIN_TOKEN` | 自己登録に使う admin Bearer (secret) | _(空=手動)_ |
| `OSTIARIUS_LABEL` | Aedilis に出すゲートウェイ表示ラベル | _(空)_ |
| `OSTIARIUS_DATA` | data ディレクトリ (DB と顔データの封緘鍵) | `./data` |
| `OSTIARIUS_BACKUP_DIR` | 施設内バックアップの複製先 (鍵とは別媒体) | _(空=無効)_ |
| `OSTIARIUS_SYNC_INTERVAL_MS` | passkey 同期間隔 | `900000` (15min) |
| `OSTIARIUS_CHALLENGE_TTL_MS` | challenge TTL | `120000` (2min) |

### 顔データの鍵とホストの前提 (2026-09-12)

顔テンプレートと顔写真の正本は Ostiarius にあり、封緘鍵は **この kiosk ホスト内で生成**して
`OSTIARIUS_DATA/face-keys.json` (0600、テンプレートと写真で別鍵) に置く。env / Infisical では
配らない ([`spec/plan/face-data-local-only.md`](spec/plan/face-data-local-only.md) §3)。

- **ホストのディスク暗号化 (BitLocker / LUKS) が必須条件。** 鍵ファイルは平文で置かれるため、
  ホストを持ち出されると暗号化 DB と鍵が同時に渡る。TPM 封緘 / OS 資格情報ストアへの格納は未決 (同 §8)。
- `OSTIARIUS_BACKUP_DIR` を `OSTIARIUS_DATA` と同じにしない (DB と鍵を同じ媒体に置かない)。
- **鍵を失うと全登録を失う。** 復旧は kiosk での再 enroll で、鍵のクラウドエスクローは作らない。
- 顔データを施設外へ出さないので、`/identity/face-photo/:userId` を Cloudflare Tunnel 等で公開しない。

> **secret の供給**: `CERNERE_PROJECT_CLIENT_SECRET` / `OSTIARIUS_KIOSK_TOKEN` / `OSTIARIUS_PRIVATE_KEY` /
> `AEDILIS_ADMIN_TOKEN` は平文保存しない方針 ([[feedback_config_and_secrets]])。
> `env-cli.config.ts` に Infisical 設定を定義済み — `npx env-cli` で取得・inject する
> (Aedilis / Memoria / Cernere と同パターン)。

> **RP ID / origin の前提**: Ostiarius・PWA・Cernere の origin / RPID は
> **同一 eTLD+1** に揃える必要がある (WebAuthn の制約)。`OSTIARIUS_RP_ID` は
> Cernere の `WEBAUTHN_RP_ID` と、`OSTIARIUS_PWA_ORIGIN` は PWA を配信する
> origin (= Cernere の `WEBAUTHN_ORIGINS` に含まれる値) と一致させること。

## API

- `POST /checkin/begin` → `generateAuthenticationOptions`。同期済み全 credential を
  `allowCredentials` に詰め、challenge を TTL 2min で保存。返り = options。
- `POST /checkin/finish` body `{ response }` → assertion を同期済み公開鍵で検証
  → OK なら credentialId から userId を引き、attestation を署名して
  `{ ok, attestation, method: 'passkey', assurance: 'medium' }` を返す。
- `POST /identity/passkey/begin|finish` は kiosk session にも接続する同一の検証経路。
- kiosk の session 管理と `GET /identity/passkey/register-hint` は `X-Ostiarius-Kiosk`
  または `/kiosk` が発行した短命 HttpOnly cookie を要求する。
- `GET /gateway-public-key` → `{ lanId, facilityId, publicKeyPem }` (初回 provision 用)。
- `GET /api/health` → `{ ok, service, version, lanUrl, lanId, facilityId, credentials, methods }`。
  `lanUrl` は現在接続中の Wi-Fi インターフェース、または OS のデフォルト経路から
  自動検出する。曖昧な場合は誤った経路を広告せず `null` を返す。
  `/checkin/*` はCloudflare Tunnel等へ公開せず、会場LAN内のブラウザから直接利用する。

### LAN-only HTTPS

本番は `OSTIARIUS_TLS_MODE=required` とし、DNS-01で取得した公開CA証明書 (`npm run tls:issue`
/ `tls:renew`、[`spec/feature/lan-tls-certificate.md`](spec/feature/lan-tls-certificate.md)) を
Infisicalから注入する。`OSTIARIUS_LAN_HOSTNAME` はLAN DNS上で現在の会場端末IPへ
解決させる。TLS設定が不足している場合、HTTPへフォールバックせず起動に失敗する。

## 起動手順

```bash
npm install
npm run typecheck   # 型チェック (緑であること)

# 環境変数を .env / .env.secrets / host env のいずれかで設定してから:
npm run dev         # tsx watch
# または
npm start
```

> dev server の起動はこのリポの運用方針上 AI 側では行わない。手元で起動する。

## 運用: Aedilis への公開鍵登録 (#167)

attestation の検証鍵として、ゲートウェイの公開鍵を Aedilis の `gateway_registry`
に登録する必要がある。経路は 2 つ。

### 自己登録 (推奨)

`AEDILIS_BASE_URL` と `AEDILIS_ADMIN_TOKEN` が **両方** 設定されていれば、
起動時に自動で `POST {AEDILIS_BASE_URL}/api/admin/gateways` へ
`{ lanId, publicKeyPem, facilityId, label }` を送って自己登録する
(`server/aedilis-register.ts`)。

- 失敗 (5xx / ネット不通) は warn しつつ数回リトライ。
- 4xx (権限/設定ミス) はリトライせず即諦め、手動 provision に切り替えるよう促す。
- どちらか欠けていれば自己登録せず、下記の手動 provision にフォールバックする。

### 手動 provision (フォールバック)

1. Ostiarius を一度起動すると、**公開鍵 PEM が起動ログ**に出力される
   (`GET /gateway-public-key` でも取得可)。
2. その PEM を Aedilis の admin API に登録する (CONTRACTS §4):

   ```bash
   curl -X POST {AEDILIS}/api/admin/gateways \
     -H "authorization: Bearer <admin Cernere token>" \
     -H "content-type: application/json" \
     -d '{
       "lanId": "<OSTIARIUS_LAN_ID>",
       "publicKeyPem": "-----BEGIN PUBLIC KEY-----\n...\n-----END PUBLIC KEY-----\n",
       "facilityId": "<OSTIARIUS_FACILITY_ID>",
       "label": "会場ゲートウェイ 1"
     }'
   ```

3. 以後 Aedilis は `POST /api/checkin/verify` で attestation を `lanId` から引いた
   この公開鍵で検証する。

## Cernere passkey export

Ostiarius は起動時 + 15min 毎に `GET {CERNERE_BASE_URL}/api/auth/passkey/export` (C++ 版は `?facilityId=` を付け、この会場の所属者だけ)
(Bearer は project client credential から取り直した service token) を呼び、公開鍵を `credentials` テーブルへ upsert
する。ネット不通時は前回キャッシュで継続 (warn ログのみ、起動は止めない)。
C++ 版は、鍵を置いた会場では、これを Cernere との[サービス間の接続](spec/interface/cernere-service-link.md)で受け取る。

## セキュリティ注記

- Ed25519 秘密鍵の供給は 2 経路 (#166):
  - **本番**: `OSTIARIUS_PRIVATE_KEY` を **Infisical / secret-agent 経由で inject**
    する。env に PEM があれば最優先で使い、平文ファイルは置かない
    ([[feedback_config_and_secrets]])。
  - **dev**: env 未設定なら `OSTIARIUS_KEY_PATH` の平文 PKCS#8 PEM ファイル
    (無ければ生成、`0600` を best-effort) にフォールバックする。dev 専用。
  - 起動ログの `key source=env|file|generated` でどの経路が使われたか確認できる。
- 個人データは保持しない。`credentials` テーブルは Cernere 由来の公開鍵 +
  userId アンカーのキャッシュのみ ([[project_personal_data_rule]])。
- 個人データは保持しない。`credentials` テーブルは Cernere 由来の公開鍵 +
  userId アンカーのキャッシュのみ ([[project_personal_data_rule]])。
- counter は best-effort。passkey は counter=0 固定が多いため、後退検知は
  warn のみで hard fail しない。

## テスト / E2E 結合確認

```bash
npm test        # vitest — assertion → attestation 発行レッグの自動 E2E
```

- `test/checkin.e2e.test.ts` が、`test/webauthn-soft-authenticator.ts` の
  ソフトウェア WebAuthn authenticator (ES256/P-256) を**「生体タップ」の代替**として
  使い、`/checkin/begin` → assertion 署名 → `/checkin/finish` → attestation 発行を
  in-process (実機・ネットワーク・Cernere 不要) で通しで確認する。発行 attestation が
  Aedilis と同一の Ed25519/SPKI 契約 (CONTRACTS §1) で検証できることまで見る。
- Cernere 同期 → **実機生体タップ** → Aedilis 出席記録 までのフルスタック結合
  (別 PC / 会場 LAN / 実機 passkey が要る部分) は [`docs/E2E-checkin.md`](docs/E2E-checkin.md)
  の runbook を参照。
