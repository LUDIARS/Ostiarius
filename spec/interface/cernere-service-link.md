# interface: Cernere とのサービス間の接続 (連携先)

会場が自分の資格で Cernere に頼む操作を、一本の接続で運ぶ。決まりの正本は Cernere の
[service-link.md](https://github.com/LUDIARS/Cernere/blob/main/spec/interface/service-link.md) で、本書は、会場機がそれをどう使うかだけを書く。

実装: `native/src/wire/service_link.cpp` (Celeritas と、Portus の `ServiceSession`・`ServiceTrust`)、
`native/src/config/service_link_config.cpp`

## 使う条件

`OSTIARIUS_SERVICE_LINK_KEY` を置いた会場だけが使う。置かなければ、今までどおり HTTP と `/ws/project` で頼む。置いた会場は、
つながらないときも HTTP へは切り替えない (原因が隠れるため)。届かない間の扱いは、どちらの運び方でも同じで、手元の控えで続ける。

| 設定 | 内容 |
|---|---|
| `OSTIARIUS_SERVICE_LINK_KEY` | 会場機の Ed25519 の秘密鍵 (PEM)。会場ごとに分ける |
| `CERNERE_SERVICE_LINK_SHA256` | Cernere の公開鍵の指紋。Cernere の起動の記録に出る。鍵を置くなら必須 |
| `CERNERE_SERVICE_LINK_URL` | 別の PC の Cernere (`wss://host:port`)。空なら同じ PC |
| `OSTIARIUS_SERVICE_LINK_NAME` | Cernere の登録の `storage_slug`。既定は `ostiarius` |

`CERNERE_PROJECT_CLIENT_ID` と `CERNERE_PROJECT_CLIENT_SECRET` も要る。どれかが足りない、形が違うときは起動しない。

## 置く順番

1. 会場機で鍵を作る: `openssl genpkey -algorithm ed25519`。秘密鍵は会場機の外へ出さない。
2. `openssl pkey -pubout` で出した公開鍵を、Cernere の管理者が `service_link.register_key` で登録する。返った指紋が、会場機の
   起動の記録に出る `cernere service link: key=…` と同じことを確かめる。
3. 登録に `identity-roster:read`、`passkey:export`、`face-consent:read`、`face-consent:revoke`、`face-revocation:read` の宣言があることを確かめる。
4. 上の設定を置いて起動する。起動の記録に `service session: open` が出れば、つながっている。

## 頼む操作

| 用途 | `module` / `action` | 置き換える口 | 待つ上限 |
|---|---|---|---|
| 公開鍵の同期 | `identity` / `passkey-export` (`facilityId`) | `GET /api/auth/passkey/export` | 15 秒 |
| 失効指示の同期 | `identity` / `face-revocations` (`facilityId`、`since`) | `GET /api/identity/face-revocations` | 15 秒 |
| 同意の写しの同期 | `identity` / `face-consents` (`facilityId`) | `GET /api/identity/face-consents` | 15 秒 |
| 同意の撤回 | `identity` / `face-consent/revoke` | `POST /api/identity/face-consent/revoke` | 15 秒 |
| 審査の候補の名簿 | `identity` / `roster` (`facilityId`) | `GET /api/identity/roster` | 8 秒 |
| 簡易チェックインの確認画面のプロフィール | `managed_project` / `get_user_data` | `/ws/project` の同じ操作 | 8 秒 |

- 答えの読み方と、失敗したときの扱いは、[cernere-passkey-export.md](cernere-passkey-export.md) と
  [cernere-face-template.md](cernere-face-template.md) のとおりで、運び方では変わらない。
- 利用者本人の token で頼むもの (同意の記録、認証コードの引き換え) と、認証の要らない同意の文面は、HTTP のまま。
- 会場は頼むだけで、この接続では要求を受けない。待ち受けの口は増えない。
- 資格を断られたら、取り直して一度だけ頼み直す。断られた要求は Cernere で動いていないため、二重にはならない。
- 会場機と Cernere は、接続の決まりの版 (今は wire v4) が同じでなければつながらない。つながらない間は、手元の控えで続ける。
- 答えが届かなかった撤回は、動いたかどうか分からない。今までどおり outbox から送り直す (撤回は二度送っても同じ結果になる)。

## 受け入れケース

| 入力・状況 | 期待結果 |
|---|---|
| 鍵を置かない | 今までと同じ要求が HTTP で出る |
| 同じデータを HTTP と、この接続で受け取る | 手元に残る行と、審査の候補が同じ |
| 設定した指紋と、つないだ相手の鍵が違う | 要求を送らない。控えで続ける |
| client secret が替わる | セッションが切れ、正しい資格になれば自分で開き直す |
| 1 つのフレームに収まらない答え | 欠けずに届く |
| 待つ間に止める | 答えを 1 秒まで待つ。届かなければ、待っている要求は失敗で終わり、止まる |
