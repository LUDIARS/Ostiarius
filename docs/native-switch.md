# C++ 版への切り替えと戻し方 (段7)

会場の Ostiarius を Node 版 (`server/`) から C++ 版 (`ostiarius-native`) へ替える手順。**始める日は利用者が決める。**
会場が開いていない時間に行い、開場までに §4 の「当日」を全部済ませる。済まなければ §5 で戻す。

- データ (`OSTIARIUS_DATA`: DB・`face-keys.json`・`gateway.key`・バックアップ) と環境変数は、Node 版と同じものをそのまま使う。
  変換は無い。CI の通し稽古 (`scripts/native/parity/scenarios-switch.ts`) で、強制終了 → 同じデータで Node → C++ → Node と入れ替え、
  鍵・passkey・顔データ・未送信の出席が引き継がれることを毎回確かめている。
- 顔推論 (`ostiarius-face-sidecar`) は替えない。止めない。Node.js も Python も PC に残す。
- **2 つの版を同じデータや写しで同時に動かさない。** 未送信の出席を二重に送る。

## 1. 切り替えの日までに決める・確かめること

| こと | 確かめ方 |
|---|---|
| どの PC で、何が Ostiarius を起動しているか | Excubitor の画面か `excubitorctl service ostiarius status --json`。Excubitor 以外 (手動・自動起動) なら §3 の 5〜7 をその起動方法に読み替える |
| その PC の Excubitor が `runtime: native` を読めるか | 2026-12-14 の Excubitor #303 より新しい版で動いていること。古いと catalog が読めず、Ostiarius を起動できない |
| `.env` / `.env.secrets` に頼っている設定が無いか | **C++ 版はこの 2 つを読まない。** 下の 1 行で名前だけを出し、catalog の `env` にも Vault の `ostiarius` の紐付けにも無いものを Vault に足す |
| `OSTIARIUS_DATA` の実際の場所 | 未設定なら checkout の `data/`。どちらの版でも同じ |
| ファイアウォール | Node 版は `node.exe` に許可が付いている。C++ 版は別の実行ファイルなので、許可を足す (§3 の 3) |
| 証明書の更新 | `npm run tls:renew` を定期的に回しているなら、`native-bin\ostiarius-native.exe tls renew` に替える (checkout の直下で、同じ環境変数で) |

```powershell
Get-Content .env, .env.secrets -ErrorAction SilentlyContinue | Where-Object { $_ -match '^\s*(?:export\s+)?([A-Za-z0-9_]+)\s*=' } | ForEach-Object { $Matches[1] } | Sort-Object -Unique
```

## 2. 配る一式

`native.yml` の Windows の job が、全部の確認に通ったときだけ `ostiarius-native-windows-x64` として残す (90 日)。
中身は `ostiarius-native.exe`、OpenSSL と Visual C++ のランタイムの DLL、控えの `MANIFEST.json` (commit と SHA-256)。
PC に OpenSSL や Visual C++ の再頒布パッケージを入れる必要は無い。**DLL は exe と同じフォルダから動かさない。**

main の最新の成功した実行から取る (GitHub へのサインインが要る)。期限が切れていたら `native` を main でもう一度走らせる。

```powershell
gh run list --repo LUDIARS/Ostiarius --workflow native.yml --branch main --status success --limit 1
gh run download <実行の番号> --repo LUDIARS/Ostiarius --name ostiarius-native-windows-x64 --dir native-bin
Get-ChildItem native-bin | Unblock-File
$m = Get-Content native-bin\MANIFEST.json -Raw | ConvertFrom-Json; $m.commit
$m.files | Where-Object { (Get-FileHash "native-bin\$($_.name)").Hash -ne $_.sha256 }   # 何も出なければ壊れていない
```

## 3. 切り替え

checkout (`${ARS_ROOT}\Ostiarius`) の直下で。1〜4 は Node 版が動いたままでよい。

1. 一式を `native-bin\` に置く (§2)。git は無視する。
2. `native-bin\ostiarius-native.exe version` が JSON を 1 行返す。返らなければここで止める (DLL の不足、ウイルス対策の隔離など)。
3. 管理者で、C++ 版への LAN からの接続を許す。範囲 (プロファイル・相手) は、いまの `node.exe` の規則に合わせる。

   ```powershell
   New-NetFirewallRule -DisplayName 'Ostiarius (C++)' -Direction Inbound -Action Allow -Protocol TCP -LocalPort 17590,17592 `
     -Program (Resolve-Path native-bin\ostiarius-native.exe) -RemoteAddress LocalSubnet
   ```

4. いまの値を控える。§4 で比べる。HTTPS だけで待つ会場 (`OSTIARIUS_TLS_MODE=required` で LAN 用の別 port が無い) は、
   `https://<OSTIARIUS_LAN_HOSTNAME>:17590` に読み替える (catalog の health も同じ。`excubitor.catalog.yaml` のコメントを参照)。

   ```powershell
   New-Item -ItemType Directory switch-check -Force | Out-Null
   Invoke-RestMethod http://localhost:17590/api/health | ConvertTo-Json -Depth 6 | Out-File switch-check\health-before.json
   Invoke-RestMethod http://localhost:17590/gateway-public-key | ConvertTo-Json | Out-File switch-check\key-before.json
   ```

5. 止める: `excubitorctl service ostiarius stop --json`。17590 を誰も待っていないことを確かめる (`Get-NetTCPConnection -LocalPort 17590 -State Listen`)。
6. データ置き場を、**同じ PC の中で**丸ごと写しておく (`face-keys.json` を USB や NAS に出さない)。1 週間問題が無ければ消す。
7. 起動設定を替える: [`native-switch/catalog.patch`](native-switch/catalog.patch) を当てた PR を main に入れ、PC の checkout に取り込む。
   Excubitor はファイルの変更を自分で読み直す。**この PR は一式を置く前に main に入れない** (取り込まれた PC で次の起動が
   「exec が存在しない」で止まる)。
8. 起動する: `excubitorctl service ostiarius start --json` → §4 の「当日」。

## 4. 会場で確かめる項目

CI では確かめられない、会場の PC・本物の相手・本物の端末の分。結果を右の欄に書く。

### 当日 (開場の前)

| # | 項目 | 期待 | 結果 |
|---|---|---|---|
| 1 | 起動ログ | `listening on` が出て、`key source=` が前と同じ | |
| 2 | `/gateway-public-key` | `key-before.json` と**完全に同じ**。違えば出席の署名が Aedilis で弾かれるので、すぐ戻す | |
| 3 | `/api/health` の `credentials` `faceTemplates` `facePending` `outbox` | `health-before.json` と同じか、同期のぶんだけ違う | |
| 4 | `/api/health` の `lanUrl` `lanTransport` `methods` `startupLanDns` `locationStatement` の有無 | 前と同じ (VPN や仮想スイッチのアドレスを案内していない) | |
| 5 | `/api/health` の `sidecar.ok` | `true` | |
| 6 | Cernere との同期 | ログに `passkey sync ok` | |
| 7 | 別の端末 (スマホ) から `lanUrl` の画面 | 開く。HTTPS の会場では証明書の警告が出ない | |
| 8 | kiosk の画面 (会場の PC の `http://localhost:17590/kiosk`) | 開き、カメラが映る | |
| 9 | 本物の passkey で出席 | Aedilis に出席が付く | |
| 10 | 登録済みの人の顔で出席 | 本人と判定され、Aedilis に出席が付く | |
| 11 | 職員のログイン、名簿、写真の表示 | 前と同じに見える | |
| 12 | スマホの簡易チェックイン、Wi-Fi の QR (使う会場だけ) | 前と同じに使える | |
| 13 | GLAB の自動出席、Cocoiru、現地確認 MFA、会場登録 (使う会場だけ) | 前と同じに使える | |
| 14 | バックアップ (`OSTIARIUS_BACKUP_DIR` がある会場だけ) | ログに `バックアップを作成`、媒体に新しいファイル | |
| 15 | `excubitorctl service ostiarius restart --json` | 戻ってきて、1〜3 がもう一度通る | |
| 16 | PC を再起動、または Wi-Fi をつなぎ直した後 | 起動し、`lanUrl` が正しい | |

### 1 週間 (計画 §6 の段7 の完了条件)

- 毎日 1 回: ログにエラーが無い、`outbox` が溜まっていない、Excubitor の画面でメモリが増え続けていない。
- Aedilis と Cernere の側で、この会場の署名の検証失敗が 0 件。
- 翌日にバックアップが増えている。証明書の更新を回す会場では、`tls renew` が 1 回通る。

全部そろったら段8 (Node 版の削除) を利用者に聞く。それまで `server/`・`node_modules/`・Node.js は消さない。

## 5. 戻し方

§4 の当日の項目がどれか 1 つでも満たせず、その場で直せないときは戻す。データはそのまま使え、C++ 版の間の登録・出席も残る。

1. `excubitorctl service ostiarius stop --json`
2. 起動設定を戻す。急ぐときは PC の checkout で `git checkout <§3-7 の 1 つ前の commit> -- excubitor.catalog.yaml`。そのあと
   GitHub で §3-7 の PR を取り消す PR を main に入れる (先に checkout を汚したままにしない)。
3. `excubitorctl service ostiarius start --json` → §4 の 1〜3・6・7。
4. ログ (Excubitor の画面) と `switch-check\` を残す。原因を調べるのに使う。

§3-6 の写しは、DB が開けないなど**データそのものが壊れたときだけ**使う。写しを取った後の出席と登録は失われる。

## 6. 版を上げるとき

止める → `native-bin` を `native-bin.previous` に名前を変える → 新しい一式を `native-bin` に置く → 起動。動いている exe は
上書きできない。ファイアウォールの許可はパスで効くので、置き場を変えなければそのまま使える。戻すときは名前を入れ替える。

## 7. Node 版と違う見え方

- 待ち受けは IPv4 だけ (ログの表示どおり `0.0.0.0`)。`localhost` は IPv4 に切り替わって届く。catalog の health は `127.0.0.1` で書く。
- Node 版は `tsx watch` で、`server/` の更新を取り込むと自分で再起動した。C++ 版は一式を置き換えて再起動するまで変わらない。
- 落ちたときに Excubitor が自動で起動し直すかは catalog の `restart_policy` で決まる。案では今と同じ (起動し直さない) にしてある。
- **passkey は、この会場の所属者の分だけを受け取る** (Node 版は全会場の全員)。この版を会場へ入れる前に §8 を済ませる。

## 8. 所属者だけを受け取る版を入れる前に

`GET …/passkey/export?facilityId=` を呼ぶ版 (この節がある commit から後の一式) では、**Cernere でその会場の
所属に登録していない人は、新しく会場で使えるようにならない。** Cernere も C++ 版になると、所属が外れた人と失効した passkey は会場の
控えから消える。会場へ入れる時期は、下の人数を見てから利用者が決める。

1. **会場ごとの人数** を Cernere の DB で見る (読むだけ。名前は出さない)。`everyone_with_passkey` と `members_with_passkey` の差が、
   その会場で使えなくなる人の上限。

   ```sql
   SELECT o.id, count(DISTINCT m.user_id) AS members, count(DISTINCT p.user_id) AS members_with_passkey,
          (SELECT count(DISTINCT user_id) FROM passkeys WHERE revoked_at IS NULL) AS everyone_with_passkey
     FROM organizations o LEFT JOIN organization_members m ON m.organization_id = o.id
     LEFT JOIN passkeys p ON p.user_id = m.user_id AND p.revoked_at IS NULL GROUP BY o.id;
   ```

2. **職員** が、その会場の組織に職員の役割 (`OSTIARIUS_STAFF_ROLES`、既定 `staff,admin`) で登録されていること。届く `roles` は
   その会場の役割だけになるので、ここに職員でない役割で登録されている人は、ほかの会場で職員でも、次の同期から職員として入れなくなる。

   ```sql
   SELECT m.organization_id, m.role, count(DISTINCT m.user_id) AS members, count(DISTINCT p.user_id) AS members_with_passkey
     FROM organization_members m LEFT JOIN passkeys p ON p.user_id = m.user_id AND p.revoked_at IS NULL
    GROUP BY m.organization_id, m.role ORDER BY 1, 2;
   ```

3. 会場の `OSTIARIUS_FACILITY_ID` の行で、`members_with_passkey` が 0 でなく、職員の役割の人が 1 人以上いること。足りなければ
   先に Cernere で所属を登録する。
4. 一式を §6 の手順で置き換え、起動ログに `passkey sync ok` が出て、その件数が 1 と合うことを見る。職員が 1 回ログインしてみる。

順番は **Ostiarius が先、Cernere の C++ 版が後**。直していない Ostiarius は C++ 版の Cernere から 400 を受け、前の控えのまま新しい人が増えない。
Cernere が C++ 版になったあとに Ostiarius を Node 版へ戻した場合も同じ (前の控えの人はそのまま使える)。

Cernere との頼み方 (HTTP か、[サービス間の接続](../spec/interface/cernere-service-link.md)) が違っても、所属者だけを受け取ることと消す条件は同じ。
接続の鍵 (`OSTIARIUS_SERVICE_LINK_KEY`) は、この入れ替えと同じ日には置かない。うまくいかないときに、どちらのせいか分からなくなる。
この版の一式には `lorica_contracts.dll` が増え、データのフォルダに `chain-records.db` と `chain-records-guest.db` ができる。どちらも戻すときに消さなくてよい。

ログに `所属者が 0 件と返りました` か `読めない行がある` が出たら、控えは消していない。Cernere の登録か応答を直せば、次の同期で追いつく。
