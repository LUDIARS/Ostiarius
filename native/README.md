# Ostiarius native (C++)

Ostiarius の Node 版 (`server/`) を C++ へ移すためのツリー。調査と計画は
[`spec/plan/native-migration.md`](../spec/plan/native-migration.md)。Node 版は最終段まで残し、
各段は Node 版から取った正解と一致することを確かめてから使う。

| 物 | 段 | 中身 |
|---|---|---|
| `ostiarius_native_core` | 段0 | attestation の署名・検証 (`base64url(JSON) + "." + base64url(Ed25519)`、CONTRACTS §1) |
| `ostiarius_native_core` (`attestation/` `config/`) | 段1 | 位置の宣言・会場登録 attestation・purpose guard、設定の読み込み (`config`・TLS・LAN HTTPS port・施設 ID・会場位置) |
| `ostiarius_native_core` (`http_security/`) | 段1 | Host / Origin 許可リスト・レート制限・要求 nonce・防御ヘッダ・転送路の分類・LAN 経路表 (middleware への組み込みは段4) |
| `ostiarius_native_core` (`store/` `face/`) | 段2 | SQLite の永続層 (7 表)、顔鍵ファイルと AES-256-GCM の封緘、顔データの正本 (テンプレート・写真・同意の写し)、roster と照合、失効・同意の適用、施設内バックアップ |
| `ostiarius_native_core` (`webauthn/` `checkin/`) | 段3 | passkey assertion の検証 (CBOR・COSE_Key・authenticatorData・clientDataJSON・署名)、begin / finish の本体 |
| `ostiarius_native_core` (`server/` `routes/` `kiosk/` `net/` `qr/`) | 段4 (前半) | 要求の守り (`server/app`)・経路表・Portus との接続・起動と停止 (`server/service`)、出席・kiosk 画面・スマホ近接・簡易チェックイン・health・位置の経路、LAN URL の検出、QR (SVG・PNG) |
| `ostiarius_native_core` (`cernere/` `onsite_mfa/` `venue_registration/` `cocoiru/`、`face/` と `checkin/` の追加分) | 段4 (後半) | 顔の照合・登録・審査の流れ、face-sidecar、現地確認 MFA・会場登録・自動チェックイン・Cocoiru、Cernere と Aedilis への送信・再送・同期 |
| `ostiarius_native_core` (`cernere/profile_client` `checkin/gateway_registration`) | 段5 | 学生プロフィールの WebSocket、Aedilis への公開鍵の自己登録、顔データの定期バックアップ |
| `ostiarius_native_core` (`acme/` `lan_dns/` `net/dns_client`) | 段6 | LAN 用の証明書の取得と更新 (ACME DNS-01)、起動時の LAN DNS の更新、権威サーバーへ直接聞く DNS クライアント |
| `web/` | 段4 | Node 版の描画から書き出した画面。CMake が実行ファイルへ埋め込む |
| `src/contracts/` | 段1・2・4・6 | Augur 契約の述語ヘッダ (28 件) と契約ランタイム (Augur のテンプレートの写し)。ctest `contracts` が違反ゼロを確かめる |
| `ostiarius-native` | 段0・4・6 | `serve` (Node 版と同じ環境変数で待ち受ける。**切り替え (段7) までは会場で使わない。手順は [`docs/native-switch.md`](../docs/native-switch.md)**)、`tls issue` / `tls renew` (LAN 用の証明書。Node 版の `npm run tls:issue` / `tls:renew` と同じ環境変数と引数)、`version` (OpenSSL・SQLite・Ed25519 の動作確認を JSON で出す) |

## 依存

- C++23、CMake 3.25 以上、GCC / Clang / MSVC (VS2022)
- OpenSSL 3 以上の開発版
- Lapilli native: `lib/lapilli` サブモジュール (`33c28e7`、Cernere と同じ) を `add_subdirectory`。
  nlohmann_json 3.11.3 は Lapilli 経由で固定取得
- Lorica (`bf6e494`): 契約つきで先に取り込み、ほかの依存にも同じものを使わせる。契約の実行時 (`lorica_contracts`) は共有ライブラリで、
  実行ファイルの隣に置く
- Portus (`cpp/`、`3265997`): HTTP / HTTPS の待受と HTTP クライアント、サービス間の資格。ライブラリ本体は C++23
- Celeritas (`5d12535`): Cernere とのサービス間の接続 (wire v4)。Portus と必ず一緒に上げる
- SQLite 3.53.4: better-sqlite3 13.0.3 の npm tarball (Node 版と同じ amalgamation) を SHA-256 固定で取得

## ビルドとテスト

```sh
git submodule update --init lib/lapilli
cmake -S native -B build-native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-native --parallel 3
ctest --test-dir build-native --output-on-failure
```

fuzz の入口は `fuzz/`。`webauthn_fuzz_smoke` (ctest) が決まった乱数で短く回す。長く回すときは Clang で:

```sh
cmake -S native -B build-fuzz -G Ninja -DOSTIARIUS_NATIVE_FUZZ=ON -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_C_COMPILER=clang
cmake --build build-fuzz --target ostiarius_native_fuzz_webauthn
build-fuzz/ostiarius_native_fuzz_webauthn -max_total_time=60
```

## Node 版との突き合わせ

```sh
# 正解の fixture (native/tests/fixtures/*.json) を Node 版の関数から作り直す。鍵は使い捨てのテスト鍵
npx tsx scripts/native/make-fixtures.ts

# 段2の往復 (DB・face-keys.json・バックアップ)。fixture は Node が書いたデータ一式と、その正規形 dump
npx tsx scripts/native/stage2-roundtrip.ts fixture
# C++ が書いたものを Node が読む (CI と同じ手順)
OSTIARIUS_STAGE2_OUT=/tmp/stage2-cpp build-native/ostiarius_native_test_stage2
npx tsx scripts/native/stage2-roundtrip.ts dump /tmp/stage2-cpp | diff -u native/tests/fixtures/stage2/expected-dump.json -

# 段3 (WebAuthn)。fixture は Node 版の答え。check は同じ入力を Node 版へ掛け直す (CI と同じ手順)
npx tsx scripts/native/webauthn-fixtures.ts fixture
npx tsx scripts/native/webauthn-fixtures.ts check
# 乱数の入力で大量に比べる
npx tsx scripts/native/webauthn-fixtures.ts random 1 40000 > /tmp/webauthn-random.json
OSTIARIUS_WEBAUTHN_FIXTURE=/tmp/webauthn-random.json build-native/ostiarius_native_test_webauthn

# 段4。画面と QR
npx tsx scripts/native/export-web.ts write      # Node 版の画面を native/web/ へ書き出す (check で確かめる)
npx tsx scripts/native/qr-fixtures.ts fixture

# 段4。Node 版と C++ 版を並べて起動し、同じ要求への応答・外部サービスへの要求・DB の行を比べる
for i in $(seq 1 12); do sudo ip addr add "10.77.0.$i/32" dev lo; done    # 施設 LAN の端末役 (無ければその手順は飛ばす)
OSTIARIUS_PARITY_LAN_ADDRESSES=$(seq -s, -f 10.77.0.%g 1 12) npx tsx scripts/native/parity/main.ts build-native/ostiarius-native
```
