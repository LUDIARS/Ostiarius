# Ostiarius の C++ 移行 — 引き継ぎ書 (段4から)

作成: 2026-12-15、更新: 2026-12-24 (段3まで)。計画の正本は [`../plan/native-migration.md`](../plan/native-migration.md)。
この文書はその計画を進めるための現状と手順・注意点だけを書く。計画と食い違ったら計画を直す。

## 1. いまの状態

| 段 | 状態 | どこに |
|---|---|---|
| 0 土台・attestation | 済 | main (`98e633d`、PR #9 をスカッシュマージ) |
| 1 純粋ロジック (http-security・config・位置の宣言など) + 契約 14 件 | 済 | 同上 |
| 2 SQLite と顔データの正本 + 契約 C-1〜6 | 済 (Node ⇄ C++ の往復が CI で一致) | 同上 |
| 3 WebAuthn の検証と begin / finish の本体 | 済 | `claude/native-stage3-webauthn` の PR |
| 4 HTTP サーバーと経路 | **未着手 (ここから)** | — |
| 5〜8 | 未着手 | 計画 §6 |

- 旧ブランチ `claude/wonderful-lovelace-yebkhm` はマージ済み。触らない。
- 他リポジトリ: LUDIARS/Portus#7 (TLS の待受 = HTTPS / wss のサーバ側) は Portus の main に入った (`39e23a1`)。段4で使う。
- CI (`.github/workflows/native.yml`): windows (MSVC) と linux (GCC・Ninja) でビルドと ctest 9 件、
  linux では加えて「C++ が書いた DB を Node が読む」往復、段3の fixture の Node 版への掛け直し、乱数の入力での比較を走らせる。

## 2. 利用者の決定 (計画 §0。蒸し返さない)

1. Portus と Lorica は各サービスが必要に応じて使う
2. UI は作らない。既存の kiosk / mobile の HTML+JS を C++ からそのまま配信する
3. HTTPS の待受は Portus (`HttpServer` + TLS)
4. QR コードは自前で書く (`qrcode` npm の出力と突き合わせる)
5. arm64 の CI は保証しない
6. ACME CLI も C++ に移す (段6)
7. catalog は Excubitor の形式に揃える (段7。Excubitor にはまだ常駐実行ファイル用の書き方が無いので段7の前に確かめる)
8. Cernere への `wss://` は Portus の WebSocket クライアントに足す (段5の前に Portus 側の PR で)

利用者への報告は**日本語**。毎回の報告の最後に「判断が要ること」(無ければ無いと書く) を付ける。
動いている会場の Ostiarius の差し替えは利用者の指示があるまでしない。

## 3. 手元での動かし方

```sh
git submodule update --init lib/lapilli
LANG=C.UTF-8 LC_ALL=C.UTF-8 cmake -S native -B build-native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-native --parallel 3
ctest --test-dir build-native --output-on-failure      # 9 件: attestation stage1 http_security config stage2 webauthn webauthn_fuzz_smoke contracts version
npm ci && npm run typecheck && npx vitest run            # Node 版 (304 件)
```

- 正解の fixture は Node 版の関数から作る: `npx tsx scripts/native/make-fixtures.ts` (段0・1)、
  `npx tsx scripts/native/stage2-roundtrip.ts fixture` (段2。何度作っても `expected-dump.json` は同じになる)、
  `npx tsx scripts/native/webauthn-fixtures.ts fixture` (段3。鍵は毎回変わる。`check` で Node 版へ掛け直す)。
- 依存: Lapilli `lib/lapilli` @ `f4aa7d5` (`Lapilli::core` / `crypto` / `net`、`lapilli::sqlite`)、OpenSSL 3 (EVP を直接使う)、
  SQLite 3.53.4 (better-sqlite3 13.0.3 の tarball から。`SQLite::SQLite3` へ redirect して lapilli_sqlite に渡す)。

## 4. 作業の型 (段0〜2で固めたもの)

- **完了条件は「Node 版から取った正解と一致」**。Node の関数を `scripts/native/*.ts` で呼んで fixture を作り、C++ の ctest で比べる。
  データの互換が要るもの (段2) は往復 (Node→C++、C++→C++、C++→Node) を正規形 JSON で比べる。
- **変異テスト**で物差しの強さを確かめる (段1: 7/7、段2: 5/5 を検出)。ファイルを戻したあとは `touch` してから再ビルドする
  (cp で戻すと mtime が古くなり、Ninja が再コンパイルしない)。
- **Augur 契約**: `native/augur.contracts.json` に登録し、述語ヘッダ `native/src/contracts/<symbol>.hpp`
  (`augur::predicates(pre, post)` / `post_only`。戻り値 void の関数の post は引数だけを受ける)。本体は
  `augur inject apply --project native --rule contract-wrap` で包む (手で書かない)。ctest `contracts` に test バイナリと契約 ID を足す。
  未移植は C-21 (段4)、C-9・12〜14・25・26 (段5)、C-8 (段6)。
  - Augur はこのリポジトリに無い。`LUDIARS/augur` を clone し、その中で `git submodule update --init lib/lapilli && npm ci`、
    `node <augur>/bin/augur.mjs ...` で使う。ランタイム `native/src/contracts/contract_runtime.hpp` は写しなので手で直さず
    `augur contracts runtime sync --project native`。
- 計画書 §6 の表の「状態」と、§4 の「段Nで決めた Node 版との差」を段ごとに更新する。`native/README.md` の表も。
- 各段は別 PR。PR 本文に段の中身・確認したこと・判断事項を書く。リポジトリのマージはスカッシュ。

## 5. 段4 (HTTP サーバーと経路) でやること

計画 §0-4・§4「Portus の取り込み」・§6 の段4の行が正本。要点:

- Portus の `HttpServer` + `Router` に、段1の守り (`http_security/`) と全経路を載せる。`GET` の画面は HTML / JS を `native/web/` へ
  そのまま出して配信する。QR (SVG・PNG) は自前。
- passkey の本体は段3の `checkin::PasskeyCheckinService` (状態コードと JSON を返す) を経路から呼ぶだけでよい。
  `CredentialIdError` は 500 (Node 版は `generateAuthenticationOptions` の throw)。出席の送信 (`AttendanceSender`) は段5。
- 要求の JSON 本文は `webauthn::parse_client_data` と同じ注意が要る: nlohmann は先頭の BOM を黙って飛ばす。
  ただし本文は Hono が `text()` (TextDecoder) で BOM を 1 つ落としてから `JSON.parse` する。
- 契約 C-21 をここで置き直す。

## 6. これまでに踏んだ落とし穴

- **Windows (MSVC)**: 警告をエラー扱いにしている。`std::getenv` は C4996 で止まる → `config::process_env()` を使う。
  Augur ランタイムの未使用引数は `/wd4100`、GCC の `-Wformat-truncation` は `-Wno-format-truncation` (どちらも CMake に理由つきで設定済み)。
- **Augur inject の include 位置**: プラットフォームの `#ifdef` の中に契約の include が入ることがある
  (`host_allowlist.cpp` で Windows だけ壊れた)。`#ifdef` の include はファイル先頭にまとめておく。
- **fixture の改行**: Windows の checkout は CRLF になる。文字列で比べる fixture は `\r` を落としてから比べる (stage2_test 参照)。
- **linux CI の apt**: ランナーの packages.microsoft.com が 403 を返すことがある。workflow でそのソースを外してから `apt-get update` している。
- **Augur CLI が書くログ** `native/logs/` は .gitignore 済み。コミットしない。
- `Store` は WAL を使うので `:memory:` では開けない。テストは一時ディレクトリに作る (webauthn_test 参照)。
- 時刻は `Store` に関数で渡す (`Clock`)。テストでは固定し、Node 側は `Date.now` を差し替える。
- TS 側の契約にも誤りがありうる (段1で C-16 が追加の待受 port を見ていなかったのを直した)。C++ と食い違ったらまず Node 版の挙動を確かめる。

## 7. 判断が要ること

いま利用者に判断を求めているものは無い。
