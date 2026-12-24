---
title: ostiarius-native のサブコマンド
type: interface
service: ostiarius
domain: tls-acme-dns01
status: implemented
---

# ostiarius-native のサブコマンド

実装: `native/src/tools/ostiarius_native_main.cpp`、`native/src/acme/`

結果は標準出力、失敗の理由は標準エラーに一行で出す。環境変数の意味は [環境変数と起動](../setup/configuration.md)に置く。

| 終了コード | 意味 |
|---|---|
| 0 | 成功。`tls renew` で更新が要らなかったときも 0 |
| 1 | 失敗。設定の誤りも含む |
| 2 | 知らないサブコマンド。使い方を標準エラーに出す |

## サービス

### cli.serve

Ostiarius を動かし、[README](README.md) の口を開く。

| 項目 | 内容 |
|---|---|
| 口 | `ostiarius-native serve` |
| 認証と認可 | 実行した利用者の権限。資格は環境変数で渡す |
| 副作用 | データベースと鍵を作るか開き、待ち受けを始める。設定があれば、LAN の DNS の A レコードを更新し、公開鍵を Aedilis に登録する |
| 使う相手 | `excubitor`。Node 版からの切り替えの日までは会場で使わない ([手順](../../docs/native-switch.md)) |

引数は無い。止める合図を受けるまで終わらない。動いているかどうかは [`service.health.read`](lan-api.md#servicehealthread) で見る。
設定が足りない、DB か鍵か証明書を開けない、LAN の DNS の更新に失敗したときは、待ち受けずに 1 で終わる。
Aedilis への登録の失敗では止まらない。

| 入力・状況 | 期待結果 |
|---|---|
| 必須の環境変数が無い | 1。名前を標準エラーに出す |
| `OSTIARIUS_TLS_MODE=required` で証明書が無い | 1。HTTP では始めない |
| 止める合図 | 受けた要求の応答を最長 10 秒待ってから 0 |

### cli.version

配った実行ファイルが、その PC で動くかを確かめる。

| 項目 | 内容 |
|---|---|
| 口 | `ostiarius-native version` |
| 認証と認可 | なし |
| 副作用 | なし。通信もしない |
| 使う相手 | `cli` |

引数は無い。標準出力に JSON を一行出す。`ostiarius_native:文字列, openssl:文字列, sqlite:文字列, ed25519:真偽`。
`ed25519` が偽なら 1 で終わる。

| 入力・状況 | 期待結果 |
|---|---|
| 必要な部品が揃っている | 0。`ed25519` は `true` |

## 証明書

会場の LAN の名前の証明書を、DNS に置いた値で所有を示して取る。流れと鍵の扱いは
[LAN 用の証明書](../feature/lan-tls-certificate.md)、token の取り方は [Excubitor からの token](../feature/acme-excubitor-token.md)にある。
取った証明書を Excubitor の Vault に登録するのは、運用者が別に行う。

`cli.tls.issue` と `cli.tls.renew` に共通の設定は次のとおり。引数は環境変数より優先し、値だけを変える。知らない引数と、
値の無い引数は失敗にする。

| 引数 | 環境変数 | 必須 | 既定と値域 |
|---|---|---|---|
| `--hostname` | `OSTIARIUS_LAN_HOSTNAME` | 必須 | 完全な名前を一つ。二度書くと後の値を使う |
| `--email` | `OSTIARIUS_ACME_EMAIL` | 必須 | 証明書の発行元に登録する連絡先 |
| `--directory` | `OSTIARIUS_ACME_DIRECTORY` | 任意 | `production` (既定)、`staging`、または URL |
| `--account-key-path` | `OSTIARIUS_ACME_ACCOUNT_KEY_PATH` | 任意 | `data/acme/account.key`。無ければ作る |
| `--output-dir` | `OSTIARIUS_ACME_OUTPUT_DIR` | 任意 | `data/acme` |
| `--renew-before-days` | `OSTIARIUS_ACME_RENEW_BEFORE_DAYS` | 任意 | 30。0 以上の数 |
| `--token` | `CLOUDFLARE_DNS_API_TOKEN` | 任意 | 省くと、同じ PC の Excubitor から受け取る。引数はプロセスの一覧に見えるので、環境変数を使う |

チェーンの形も共通とする。

```text
tls-issue
├─ token                    Cloudflare の token を受け取る
├─ due        after token   今の証明書の期限を見る (renew だけ)
├─ order      after due     発行元に注文する
├─ prove      after order   所有を示す
│  ├─ place                       TXT を置く
│  ├─ propagate   after place     権威サーバーに行き渡るのを待つ
│  ├─ self-check  after propagate 自分で引いて確かめる
│  └─ validate    after self-check  発行元の確認を待つ
└─ download   after prove   証明書を受け取り、二つのファイルに書く
```

| 単位 | `after` | 必須 | 結果 | 失敗の理由 | 実行する所 | 上限の時間 |
|---|---|---|---|---|---|---|
| `token` | - | 必須 | なし。秘密 | `token-unavailable` (再試行可) | `excubitor` の `POST /api/v1/secrets/resolve` | 10 秒 |
| `due` | `token` | 必須 | `due:真偽` | なし。読めなければ更新が要るとみなす | 自分 | 1 秒 |
| `order` | `due` | 必須 | なし | `acme-refused` (再試行不可)、`acme-unavailable` (再試行可) | 証明書の発行元 | 60 秒 |
| `prove` | `order` | 必須 | なし | 子の失敗 | 自分 | 580 秒 |
| `place` | - | 必須 | なし | `dns-refused` (再試行不可)。残る副作用は `none` | Cloudflare | 30 秒 |
| `propagate` | `place` | 必須 | なし | `not-propagated` (再試行可)。残る副作用は `partial` (TXT が一つ) | DNS | 120 秒 |
| `self-check` | `propagate` | 必須 | なし | `not-propagated` (再試行可) | DNS | 215 秒 |
| `validate` | `self-check` | 必須 | なし | `acme-refused` (再試行不可)、`acme-unavailable` (再試行可) | 証明書の発行元 | 215 秒 |
| `download` | `prove` | 必須 | `expiresAt:Time` | `acme-unavailable` (再試行可)、`write-failed` | 証明書の発行元 | 215 秒 |

- 深さは 3、単位は最大 10。`issue` では `due` を作らず、`order` は `token` を待つ。
- `propagate` は今のコードの上限、`self-check`、`validate`、`download` は今のコードの 10 回の試しの間隔 (5、10、20 秒、以後 30 秒) を足した
  長さとした。ほかの上限と `timeoutMs` は、今のコードには無く、本書で決めた値である。
- `timeoutMs` は 900000。単位の上限を順に足した 866 秒と、後片付けの 30 秒を切り上げた。
- 置いた TXT は、成否にかかわらず、根を終える前に消す。失敗した単位の後では兄弟を始められないので、単位にはしない。
  消せなくても結果は変えず、標準エラーに知らせる。TXT の有効な時間は 120 秒である。

| 切り替え | 内容 |
|---|---|
| 今の口 | 終わるまで何も出さず、最後に一行を出す。全体の上限は無い。発行元への一回の要求は最長 120 秒で、5 回まで送り直す |
| 今の相手 | 運用者と、定期の実行 |
| 変わること | 段ごとの進み具合が出て、15 分で打ち切る |
| 並べて動かす間 | 終了コードと最後の一行を変えなければ、並べない |

### cli.tls.issue

証明書をいつも新しく取る。

| 項目 | 内容 |
|---|---|
| 口 | `ostiarius-native tls issue [--<引数> <値> ...]` |
| 認証と認可 | Cloudflare の token。Excubitor から受け取るときは、その PC の agent の token |
| 副作用 | 発行元にアカウントと注文を作り、TXT を置いて消し、`fullchain.pem` と `privkey.pem` を上書きする |
| 使う相手 | `cli` |

要求とチェーンは上の共通のもの。成功は 0 で、`Certificate issued.` で始まる一行。登録する環境変数の名前だけを示し、鍵や証明書は出さない。

| 入力・状況 | 期待結果 |
|---|---|
| `--hostname` も環境変数も無い | 1。足りない名前を出す。token を取りに行かない |
| 知らない引数 | 1。`Invalid CLI option` |
| 権威サーバーに TXT が 120 秒で出ない | 1。置いた TXT は消し、証明書のファイルは変えない |

### cli.tls.renew

今の証明書の期限が近いときだけ取り直す。

| 項目 | 内容 |
|---|---|
| 口 | `ostiarius-native tls renew [--<引数> <値> ...]` |
| 認証と認可 | `cli.tls.issue` と同じ。更新が要らないときも token を取りに行く |
| 副作用 | 期限が近ければ `cli.tls.issue` と同じ。そうでなければ無い |
| 使う相手 | `cli` (定期の実行) |

`fullchain.pem` が無い、読めない、期限まで `--renew-before-days` 日以内なら取り直す。それ以外は `already valid` と出して 0 で終わる。
チェーンでは、`due` の結果が偽なら、後ろの単位を足さずに根を `succeeded` にする。

| 入力・状況 | 期待結果 |
|---|---|
| 期限まで 60 日 (既定の 30 日) | 0。`already valid`。ファイルは変えない |
| 期限まで 10 日 | `cli.tls.issue` と同じ |
| `fullchain.pem` が壊れている | 取り直す |
