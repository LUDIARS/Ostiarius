# Ostiarius の C++ 移行 — 引き継ぎ書 (段7から)

作成: 2026-12-15、更新: 2026-12-24 (段7 の準備まで)。計画の正本は [`../plan/native-migration.md`](../plan/native-migration.md)。
この文書はその計画を進めるための現状と手順・注意点だけを書く。計画と食い違ったら計画を直す。

## 1. いまの状態

| 段 | 状態 | どこに |
|---|---|---|
| 0 土台・attestation | 済 | main (`98e633d`、PR #9 をスカッシュマージ) |
| 1 純粋ロジック (http-security・config・位置の宣言など) + 契約 14 件 | 済 | 同上 |
| 2 SQLite と顔データの正本 + 契約 C-1〜6 | 済 (Node ⇄ C++ の往復が CI で一致) | 同上 |
| 3 WebAuthn の検証と begin / finish の本体 | 済 | main (`34149b7`、PR #11) |
| 4a 守り・経路表・出席・kiosk 画面・簡易チェックイン・QR | 済 | main (`6b58e89`、PR #12) |
| 4b 顔照合・職員・登録・審査・写真 | 済 | main (`049fbf3`、PR #13) |
| 4c 現地確認 MFA・会場登録・Cocoiru・自動出席 | 済 | 同上 |
| 5 外部連携の残り (学生プロフィールの WS・自己登録・バックアップ) | 済 | main (`70b84df`、PR #14) |
| 6 LAN DNS・ACME CLI + 契約 C-8 | 済 | main (`c8c4d1f`、PR #15) |
| 7 の準備 (配る一式・通し稽古・起動設定の案・手順書) | 済 | main (`b95bfea`、PR #16)。手順は [`docs/native-switch.md`](../../docs/native-switch.md) |
| 7 切り替え・8 Node 版の削除 | 利用者の指示待ち | 計画 §6 |

- 旧ブランチ `claude/wonderful-lovelace-yebkhm` はマージ済み。触らない。
- 他リポジトリ: LUDIARS/Portus#7 (TLS の待受 = HTTPS / wss のサーバ側) は Portus の main に入った (`39e23a1`)、Portus#10 (接続を受けた側のアドレス) も入った (`47a523a`)。
- CI (`.github/workflows/native.yml`): windows (MSVC) と linux (GCC・Ninja) でビルドと ctest 13 件、
  Node 版と C++ 版を並べた比較 (`scripts/native/parity/`。Windows は配る一式そのものを、使い捨ての仮想スイッチで会場の口の役を作って比べる)。どちらでも ACME の CLI と LAN DNS の
  比較 (`scripts/native/acme-parity/`。外へは出ない) を走らせる。linux では加えて
  「C++ が書いた DB を Node が読む」往復、段3・4の fixture の Node 版への掛け直し、乱数の入力での比較を走らせる。

## 2. 利用者の決定 (計画 §0。蒸し返さない)

1. Portus と Lorica は各サービスが必要に応じて使う
2. UI は作らない。既存の kiosk / mobile の HTML+JS を C++ からそのまま配信する
3. HTTPS の待受は Portus (`HttpServer` + TLS)
4. QR コードは自前で書く (`qrcode` npm の出力と突き合わせる)
5. arm64 の CI は保証しない
6. ACME CLI も C++ に移す (段6)
7. catalog は Excubitor の形式に揃える (段7。常駐の実行ファイル用に `runtime: native` が入った。案は `docs/native-switch/catalog.patch`)
8. Cernere への `wss://` は Portus の WebSocket クライアントに足す (段5の前に Portus 側の PR で)

利用者への報告は**日本語**。毎回の報告の最後に「判断が要ること」(無ければ無いと書く) を付ける。
動いている会場の Ostiarius の差し替えは利用者の指示があるまでしない。

## 3. 手元での動かし方

```sh
git submodule update --init lib/lapilli
LANG=C.UTF-8 LC_ALL=C.UTF-8 cmake -S native -B build-native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-native --parallel 3
ctest --test-dir build-native --output-on-failure      # 13 件
npm ci && npm run typecheck && npx vitest run            # Node 版 (304 件)
```

- 正解の fixture は Node 版の関数から作る: `npx tsx scripts/native/make-fixtures.ts` (段0・1)、
  `npx tsx scripts/native/stage2-roundtrip.ts fixture` (段2。何度作っても `expected-dump.json` は同じになる)、
  `npx tsx scripts/native/webauthn-fixtures.ts fixture` (段3。鍵は毎回変わる。`check` で Node 版へ掛け直す)。
- 依存: Lapilli `lib/lapilli` @ `f4aa7d5` (`Lapilli::core` / `crypto`、`lapilli::sqlite`)、Portus `47a523a`、OpenSSL 3 (EVP を直接使う)、
  SQLite 3.53.4 (better-sqlite3 13.0.3 の tarball から。`SQLite::SQLite3` へ redirect して lapilli_sqlite に渡す)。

## 4. 作業の型 (段0〜2で固めたもの)

- **完了条件は「Node 版から取った正解と一致」**。Node の関数を `scripts/native/*.ts` で呼んで fixture を作り、C++ の ctest で比べる。
  データの互換が要るもの (段2) は往復 (Node→C++、C++→C++、C++→Node) を正規形 JSON で比べる。
- **変異テスト**で物差しの強さを確かめる (段1: 7/7、段2: 5/5 を検出)。ファイルを戻したあとは `touch` してから再ビルドする
  (cp で戻すと mtime が古くなり、Ninja が再コンパイルしない)。
- **Augur 契約**: `native/augur.contracts.json` に登録し、述語ヘッダ `native/src/contracts/<symbol>.hpp`
  (`augur::predicates(pre, post)` / `post_only`。戻り値 void の関数の post は引数だけを受ける)。本体は
  `augur inject apply --project native --rule contract-wrap` で包む (手で書かない)。ctest `contracts` に test バイナリと契約 ID を足す。
  28 件すべて移した。
  - Augur はこのリポジトリに無い。`LUDIARS/augur` を clone し、その中で `git submodule update --init lib/lapilli && npm ci`、
    `node <augur>/bin/augur.mjs ...` で使う。ランタイム `native/src/contracts/contract_runtime.hpp` は写しなので手で直さず
    `augur contracts runtime sync --project native`。
- 計画書 §6 の表の「状態」と、§4 の「段Nで決めた Node 版との差」を段ごとに更新する。`native/README.md` の表も。
- 各段は別 PR。PR 本文に段の中身・確認したこと・判断事項を書く。リポジトリのマージはスカッシュ。

## 5. 直すとき・足すときの場所

- 経路: `native/src/routes/*_routes.{hpp,cpp}` に `add_…_routes(router, deps)` を書き、`server/service.cpp` の
  `add_routes` から呼ぶ。部品の寿命は `Service` が持つ。ハンドラは実行権を持って呼ばれるので、状態に mutex は要らない。
- 外部への HTTP は注入された `server::Fetch` を使う (待つ間だけ実行権を手放す)。外部を待ったあとは、セッションがまだ有効かを
  Node 版と同じ場所で見直す。定期処理は `server/periodic` (前の回が終わるまで次を始めない)。
- 並走の手順は `scripts/native/parity/scenarios-*.ts` に足す。手順は片側ずつの関数で、どちらの側かを見ない。
  乱数・時刻・port は `normalize.ts` が目印に置き換える。`lan(n)` は LAN の n 台目の端末。1 台あたり毎分 30 回で 429 になる。
- 手元で全部の手順を走らせるには、LAN の端末役と会場の口の役を作る (`native.yml` の "Same answers as the Node server" と同じ)。
- ACME と LAN DNS の手順は `scripts/native/acme-parity/scenarios.ts`。答えの差し替えは経路ごと、待ち時間は実際には待たずに記録する。

## 5b. 段7 (切り替え)

手順・戻し方・会場で確かめる項目は [`docs/native-switch.md`](../../docs/native-switch.md)。**利用者の指示があるまで始めない。**

- `excubitor.catalog.yaml` は変えていない。main に入れて取り込むとその PC で効くので、案は `docs/native-switch/catalog.patch` に置いた。
  Excubitor (`efcba3e`) の読み込みと起動前の検査に掛けて確かめてある。catalog を直したら patch も作り直す (CI が当たることを見る)。
- 配る一式は `scripts/native/bundle-windows.ps1` が作り、`bundle-smoke.ts` が PATH に頼らず動くことと OS の証明書ストアでの検証を確かめる。
- まだ確かめていないこと: 会場の Windows 機での起動、本物の Cernere・Aedilis・Excubitor・Cloudflare・Let's Encrypt・face-sidecar・
  本物の端末との通し、長時間の稼働。どれも手順書 §4 の項目に入れた。手元 (Linux) では 40 万回の要求と 400 回の同期でメモリが増えないことまで見た。

### 決めた違い: passkey は会場の所属者だけ (2026-12-24 利用者の決定)

C++ 版だけが `passkey/export?facilityId=` で求める。Node 版は直さない。並走では `harness.ts` が、側ごとに決めた形の要求を同じ印にして比べる
(どちらかが決めた形から外れれば差になる)。会場へ入れる前の確認は [`docs/native-switch.md`](../../docs/native-switch.md) §8。

## 6. これまでに踏んだ落とし穴

- **Windows (MSVC)**: 警告をエラー扱いにしている。`std::getenv` は C4996 で止まる → `config::process_env()` を使う。
  Augur ランタイムの未使用引数は `/wd4100`、GCC の `-Wformat-truncation` は `-Wno-format-truncation` (どちらも CMake に理由つきで設定済み)。
- **Augur inject の include 位置**: プラットフォームの `#ifdef` の中に契約の include が入ることがある
  (`host_allowlist.cpp` で Windows だけ壊れた)。`#ifdef` の include はファイル先頭にまとめておく。
- **Node の版**: CI は 24.14.1 に固定している。`Buffer.from(…, 'base64url')` は非 latin1 の文字で版ごとに答えが違う。fixture は
  この版で作り、版で変わる答えは比べない。
- **fixture の改行**: Windows の checkout は CRLF になる。文字列で比べる fixture は `\r` を落としてから比べる (stage2_test 参照)。
- **linux CI の apt**: ランナーの packages.microsoft.com が 403 を返すことがある。workflow でそのソースを外してから `apt-get update` している。
- **Augur CLI が書くログ** `native/logs/` は .gitignore 済み。コミットしない。
- `Store` は WAL を使うので `:memory:` では開けない。テストは一時ディレクトリに作る (webauthn_test 参照)。
- **OpenSSL の版**: Linux の CI は 3.0、Windows は choco の 4.x。4.x では `X509_REQ_get_subject_name` などが const を返すので、中を書き換えずに作って渡す。
- **Windows のパスを文字列にするとき**は `path.string()` を使わない。Windows の文字コードに無い字を含むフォルダで例外になり、
  ログにも UTF-8 でない文字が混ざる。`lapilli::fs::to_utf8` を使う (`bundle-smoke.ts` が日本語のフォルダで起動して見張る)。
- 時刻は `Store` に関数で渡す (`Clock`)。テストでは固定し、Node 側は `Date.now` を差し替える。
- TS 側の契約にも誤りがありうる (段1で C-16 が追加の待受 port を見ていなかったのを直した)。C++ と食い違ったらまず Node 版の挙動を確かめる。

## 7. 判断が要ること

いま利用者に判断を求めているものは無い。
