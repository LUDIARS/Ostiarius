---
title: 画面から始めるチェーンの運び方
type: interface
service: ostiarius
domain: process-chain
status: implemented
---

# 画面から始めるチェーンの運び方

外を待つ口を、画面を待たせずに受ける形。AIFormat の `protocol/chain-carriage.md`「画面: HTTPS」に従う。C++ 版だけが持つ。
実装: `native/src/chain/`、`native/src/routes/chain_routes.cpp`。

今この形で始められるのは次の五つ。ほかの `チェーン (運び方は未確定)` の口は、一つの応答で最後まで待つ。

| 操作 | 口 | 番号 (版 1) | 持ち主 |
|---|---|---|---|
| [`enroll.session.start`](staff-enroll.md#enrollsessionstart) | `POST /identity/enroll/start` | `0x1001` | 職員 |
| [`enroll.consent.record`](staff-enroll.md#enrollconsentrecord) | `POST /identity/enroll/consent` | `0x1002` | 職員 |
| [`review.reenroll.start`](staff-enroll.md#reviewreenrollstart) | `POST /identity/review/reenroll/start` | `0x1003` | 職員 |
| [`checkin.passkey.finish`](checkin.md#checkinpasskeyfinish) | `POST /checkin/finish` | `0x1004` | 画面の鍵 |
| [`checkin.session.submit`](checkin.md#checkinsessionsubmit) | `POST /checkin/session` | `0x1005` | 画面の鍵 |

番号は、保存した記録がどの操作のものかを見分ける値で、相手に送らない。サービス間の契約には割り当てない `0x10` 台から取り、台帳には載せない。

## 始め方

口は今と同じ。**本文の最上位に `ctx` があれば、チェーンとして受ける。** `ctx` が無ければ、今までどおり一度に答える。

```json
{ "studentAuthCode": "...", "ctx": { "chain": "<UUID v4>", "call": "1", "unitLimit": 256 } }
```

- 職員の操作では、職員の資格 (`x-ostiarius-staff`) は今と同じ。記録の持ち主は、その職員の利用者 ID とする。
- 出席の二つはログイン前の画面から来るので、**画面が作った鍵**を `x-ostiarius-chain-key` で送る。決まりは AIFormat の
  `protocol/chain-carriage.md`「チェーンの鍵」に従う。始めるチェーンごとに 32 byte の乱数を作り、base64url (43 文字) にする。
  URL、本文、cookie に入れず、ページのメモリにだけ置く。サーバーは SHA-256 だけを持ち主として残す。
- ほかの origin の画面には、preflight で尋ねられたときだけ、この header を許す。
- 受け付けたら 200 で封筒を返す。`pending` でも `failed` でも 200 とする。
- 応答が届かなければ、同じ本文をもう一度送る。二度は動かず、今の様子が返る。

## 続きの読み方

| 操作 | 口 | 本文 |
|---|---|---|
| `ReadChain` | `GET /api/chains/{chain}/{call}?afterSeq=<整数>` | なし |
| `CancelChain` | `POST /api/chains/{chain}/{call}/cancel` | `cancelId`、`reason` |

- 始めた職員の資格か、始めたときの鍵が要る。両方あれば職員として扱う。ほかの職員や違う鍵には `CHAIN_NOT_FOUND` で、無いものと見分けられない。資格を取り直しても、同じ職員なら読める。
- `pending` の間、画面は 2 秒以上の間隔で読む。push を受ける WebSocket は、まだ無い。
- 五つの操作はどれも取り消しを受けず、`CHAIN_CANCEL_UNSUPPORTED` を返す。
- `/api/chains` の下は[機微な経路](README.md#共通の決まり)とする。

## 断り方

始める前に断るときは、`{"error":{"code","retryable","message"}}` を返す。Host や Origin、LAN の外、回数の上限の拒否は、
チェーンより先に今の形 (`{"error":"lan_only"}` など) で返る。

| HTTP | `code` | 条件 |
|---|---|---|
| 400 | `CHAIN_INVALID_ARGUMENT` | `ctx` の形が違う、必須の項目が無いか空、`accepted` が `true` でない |
| 401 | `CHAIN_UNAUTHENTICATED` | 職員の資格が無い、切れた。鍵が無い、形が違う |
| 403 | `CHAIN_FORBIDDEN` | ほかの職員が始めた登録への同意 |
| 404 | `CHAIN_NOT_FOUND` | 知らないチェーン、ほかの職員や、ほかの鍵で始めたチェーン |
| 409 | `CHAIN_CONFLICT` | 同じ `chain` で、中身の違う要求 |
| 410 | `CHAIN_GONE` | 終わってから 1 時間を過ぎた |
| 429 | `CHAIN_BUSY` | 16 件が動いている。職員の操作と、画面の鍵の操作で別々に数える |
| 503 | `CHAIN_UNAVAILABLE` | 停止中、記録の置き場を開けない |

## 記録と再起動

- 記録は `{OSTIARIUS_DATA}/chain-records.db` (職員の操作) と `chain-records-guest.db` (画面の鍵の操作) に置く。施設の正本の DB とは分け、施設内バックアップにも入れない。
- 記録に入るのは、段の状態、結果、持ち主と、登録する生徒の ID。認証コード、token、鍵、出席の証明、要求の本文は書かない。終わってから 24 時間で消す。
- 段を始めたことを保存してから、外へ頼む。途中でプロセスが落ちたら、次の起動で `failed` (`interrupted`) になり、もう一度は頼まない。
  残った副作用は `unknown` とする。
- 開いている間は、ほかのプロセスに開かせない。開けなければ、開けるようになるまでチェーンの要求だけを `CHAIN_UNAVAILABLE` で断る。
  一度に答える口は、そのまま使える。
- 登録のセッションはメモリにだけある。再起動の前に始めた `enrollId` は、記録に残っていても 410 `enroll_expired` になる。

## 受け入れケース

| 入力・状況 | 期待結果 |
|---|---|
| Cernere がすぐ答える | 200 で `succeeded`。`data` は、一度に答える口の応答と同じ |
| Cernere の答えが遅い | 約 1 秒で `pending`。後から読むと `succeeded` |
| 動いている間に、同じ要求をもう一度送る | 今の様子が返る。Cernere への要求は増えない |
| 17 件目を始める | 429 `CHAIN_BUSY`。`ctx` の無い要求は受ける |
| Cernere に同意を頼んでいる間に落ちて、起動し直す | `failed`。`record` は `interrupted`、残った副作用は `unknown` |
| 記録のファイルを見る | 認証コード、token、鍵が無い |
| 出席を頼んだ後、違う鍵で読む | 404 `CHAIN_NOT_FOUND` |
