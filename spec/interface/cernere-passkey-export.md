# interface: Cernere passkey export (連携先 — 取得)

Ostiarius が Cernere から passkey 公開鍵を取り込むための外部接点。Ostiarius は
**クライアント側**。実装: `native/src/cernere/credential_sync` (Node 版は `server/cernere-sync.ts`)。鍵を置いた会場の C++ 版は、同じ内容を
[サービス間の接続](cernere-service-link.md)で受け取る。所属者だけを求めることと、控えから消す条件は、どちらの運び方でも同じ。

## エンドポイント

- `GET {CERNERE_BASE_URL}/api/auth/passkey/export?facilityId={OSTIARIUS_FACILITY_ID}` — この会場 (Cernere の組織) の所属者の分だけを
  求める。Node 版の Ostiarius は `facilityId` を付けず、全会場の全員を受け取る。
- 認証: `Authorization: Bearer {service token}`。通常は
  `CERNERE_PROJECT_CLIENT_ID` / `CERNERE_PROJECT_CLIENT_SECRET` で
  `POST /api/auth/login` を呼んで取得・更新する。`CERNERE_SERVICE_TOKEN` は
  手動確認時だけ使う固定Bearerの代替経路。
- 呼び出し頻度: 起動時 1 回 + `OSTIARIUS_SYNC_INTERVAL_MS` 毎 (既定 15min)。

## Ostiarius が期待するレスポンス形

`cernere-sync.ts` の `ExportResponse` / `ExportedCredential` が期待する形:

```jsonc
{
  "facilityId": "uuid",          // 任意。「これがこの会場の全部」の印 (C++ 版の Cernere だけが返す)
  "credentials": [
    {
      "userId": "string",          // 必須 (欠けると skip)
      "credentialId": "string",    // base64url、必須
      "publicKey": "string",       // base64 COSE、必須
      "counter": 0,                // 任意 (数値以外は 0)
      "transports": ["internal"],  // 任意 (配列以外は [])
      "roles": ["member"],         // 任意。この会場での役割
      "facilityIds": ["uuid"]      // 任意。あって自分の会場を含まない行は取り込まない
    }
  ]
}
```

- `credentials` が配列でなければ空配列扱い。
- `userId` / `credentialId` / `publicKey` のいずれかが欠ける行は skip。
- 取り込んだ行は `credentials` テーブルへ upsert ([data/credentials.md](../data/credentials.md))。

### 控えから消すとき (C++ 版の Ostiarius だけ)

応答の `facilityId` が自分の会場と同じなら、応答に無い行を、取り込みと同じ 1 つの transaction で消す (所属が外れた人・失効した passkey)。
次のときは足すだけで、1 件も消さない。

- 応答に `facilityId` が無い (Node 版の Cernere)。
- 自分の会場の行が 0 件で、控えに行がある。所属の登録漏れで会場の全員が使えなくなるのを防ぐ。警告を残す。
- 必須の値が欠けた行が混ざっている。応答が崩れていて、無い行が本当に無いとは言えない。警告を残す。

`facilityId` があって自分の会場と違う応答は、失敗として扱い、取り込みもしない。

## エラー時の挙動 (Ostiarius 側)

- 非 2xx / ネット不通 / JSON 不正 → warn のみ、前回キャッシュで継続 (hard fail しない)。

## 前提

- `CERNERE_BASE_URL` は末尾スラッシュ除去済み。
- WebAuthn の RP ID / origin は Cernere と同一 eTLD+1 に揃える
  (`OSTIARIUS_RP_ID` = Cernere `WEBAUTHN_RP_ID`、`OSTIARIUS_PWA_ORIGIN` は
  Cernere `WEBAUTHN_ORIGINS` に含まれる値)。

## 関連

- 同期機能: [feature/cernere-passkey-sync.md](../feature/cernere-passkey-sync.md)
- secret: [setup/secrets.md](../setup/secrets.md)
