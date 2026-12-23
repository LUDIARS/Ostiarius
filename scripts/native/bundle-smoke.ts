// 配る一式 (bundle-windows.ps1 の出力) が、それだけで動くこと。
//
//   npx tsx scripts/native/bundle-smoke.ts <一式のフォルダ> --trust-store
//
//   1. 空白と日本語を含むフォルダへ写し、PATH を Windows の System32 だけにして起動する
//   2. OpenSSL と Visual C++ のランタイムを、一式のフォルダから読んでいる (PC に入っている別の版ではない)
//   3. 外への HTTPS は OS の証明書ストアで検証する: 知らない認証局なら断り、ストアに入れると通る
//
// 3 のために、試験用の証明書を Windows の Root ストアへ入れて、終わったら消す。使い捨ての CI の機械だけで動かすこと
// (--trust-store はその確認)。Linux では SSL_CERT_FILE で代える (この script 自体の確認用)。

import { execFileSync, spawn } from 'node:child_process';
import { copyFileSync, mkdirSync, mkdtempSync, readdirSync, realpathSync, rmSync, writeFileSync } from 'node:fs';
import { createServer } from 'node:https';
import { createServer as createTcpServer, type AddressInfo } from 'node:net';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { selfSignedCertificate } from './parity/certificate.ts';

const START_TIMEOUT_MS = 30_000;
const isWindows = process.platform === 'win32';
const [bundle, flag] = process.argv.slice(2);
if (!bundle || flag !== '--trust-store') {
  console.error('usage: bundle-smoke.ts <一式のフォルダ> --trust-store');
  process.exit(2);
}

function check(what: string, isOk: boolean, detail = ''): void {
  if (!isOk) throw new Error(`NG - ${what}\n${detail}`);
  console.log(`ok - ${what}`);
}

const work = mkdtempSync(join(tmpdir(), 'ostiarius-bundle-'));
const home = join(work, '配布 テスト');
mkdirSync(home);
// cpSync は Windows で ASCII でない写し先を取り違えるので、1 つずつ写す。
for (const name of readdirSync(bundle)) copyFileSync(join(bundle, name), join(home, name));
const executable = join(home, isWindows ? 'ostiarius-native.exe' : 'ostiarius-native');
const systemRoot = process.env.SystemRoot ?? '';
const bareEnv: Record<string, string> = isWindows
  ? { SystemRoot: systemRoot, PATH: join(systemRoot, 'System32'), TEMP: work, TMP: work }
  : { PATH: '/usr/bin' };

const { certificate, privateKey } = selfSignedCertificate('localhost');
const certificateFile = join(work, 'test-ca.pem');
writeFileSync(certificateFile, certificate);

/** 起動して、最初の passkey の同期の結果が出るまでのログと、読み込んだ DLL を返す。 */
async function startOnce(upstream: number, extra: Record<string, string>): Promise<{ log: string; modules: string[] }> {
  const probe = createTcpServer();
  await new Promise<void>((resolve) => { probe.listen(0, '127.0.0.1', resolve); });
  const { port } = probe.address() as AddressInfo;
  await new Promise((resolve) => { probe.close(resolve); });
  const child = spawn(executable, ['serve'], {
    cwd: home,
    env: { ...bareEnv, OSTIARIUS_PORT: String(port), OSTIARIUS_LAN_ID: 'smoke', OSTIARIUS_FACILITY_ID: '3f8b6f52-6a0f-4c52-9a7d-2b1c8c1f0a11',
      CERNERE_BASE_URL: `https://localhost:${upstream}`, CERNERE_SERVICE_TOKEN: 'smoke', OSTIARIUS_RP_ID: 'localhost',
      OSTIARIUS_PWA_ORIGIN: 'http://localhost', OSTIARIUS_KIOSK_TOKEN: 'smoke', OSTIARIUS_FACE_CONSENT_SOURCE: 'local', ...extra },
  });
  let log = '';
  try {
    await new Promise<void>((resolve, reject) => {
      const timer = setTimeout(() => reject(new Error(`同期の結果が出ない:\n${log}`)), START_TIMEOUT_MS);
      const read = (chunk: Buffer) => {
        log += chunk.toString();
        if (log.includes('listening on') && /passkey sync (ok|失敗)/.test(log)) { clearTimeout(timer); resolve(); }
      };
      child.stdout.on('data', read);
      child.stderr.on('data', read);
      child.on('error', reject);
      child.on('exit', (code) => reject(new Error(`終わった (${code}):\n${log}`)));
    });
    const health = await fetch(`http://127.0.0.1:${port}/api/health`);
    check('/api/health が答える', health.ok, await health.text());
    // 待ち受けは IPv4 だけ。localhost が先に ::1 へ引かれる機械でも、kiosk の画面は localhost で開く。
    check('localhost の名前でも答える', (await fetch(`http://localhost:${port}/api/health`)).ok);
    const modules = isWindows
      ? execFileSync('powershell', ['-NoProfile', '-Command', `[Console]::OutputEncoding=[Text.Encoding]::UTF8; (Get-Process -Id ${child.pid}).Modules.FileName`], { encoding: 'utf8' }).split(/\r?\n/).filter(Boolean)
      : [];
    return { log, modules };
  } finally {
    child.removeAllListeners('exit');
    const exited = new Promise((resolve) => { child.once('exit', resolve); });
    if (child.exitCode === null && child.kill('SIGKILL')) await exited;
  }
}

const trust = (isTrusted: boolean): void => {
  if (!isWindows) return;
  execFileSync('certutil', isTrusted ? ['-addstore', '-f', 'Root', certificateFile]
    : ['-delstore', 'Root', execFileSync('openssl', ['x509', '-in', certificateFile, '-noout', '-serial'], { encoding: 'utf8' }).trim().replace('serial=', '')], { stdio: 'pipe' });
};

const cernere = createServer({ cert: certificate, key: privateKey }, (incoming, outgoing) => {
  outgoing.writeHead(200, { 'content-type': 'application/json' });
  outgoing.end(JSON.stringify({ credentials: incoming.url?.startsWith('/api/auth/passkey/export') ? [{ userId: 'u', credentialId: 'c', publicKey: 'k', counter: 0 }] : [] }));
});
try {
  const version = JSON.parse(execFileSync(executable, ['version'], { cwd: home, env: bareEnv, encoding: 'utf8' })) as { ed25519: boolean };
  check('PATH に頼らず version が動く', version.ed25519, JSON.stringify(version));
  await new Promise<void>((resolve) => { cernere.listen(0, '127.0.0.1', resolve); });
  const { port } = cernere.address() as AddressInfo;

  const refused = await startOnce(port, {});
  check('知らない認証局の Cernere とは通信しない', refused.log.includes('passkey sync 失敗') && !refused.log.includes('HTTP 200'), refused.log);
  console.log(refused.log.split(/\r?\n/).find((line) => line.includes('passkey sync')));
  if (isWindows) {
    const [mine, runtime] = [realpathSync.native(home).toLowerCase(), refused.modules.filter((file) => /\\(libcrypto|libssl|msvcp\d|vcruntime\d|concrt\d)[^\\]*\.dll$/i.test(file))];
    check('OpenSSL と VC ランタイムは一式のフォルダのもの', runtime.length >= 3 && runtime.every((file) => realpathSync.native(file).toLowerCase().startsWith(mine)), runtime.join('\n'));
  }
  trust(true);
  const accepted = await startOnce(port, isWindows ? {} : { SSL_CERT_FILE: certificateFile });
  check('OS の証明書ストアにある認証局の Cernere と HTTPS で同期できる', accepted.log.includes('passkey sync ok: upserted 1'), accepted.log);
} finally {
  cernere.closeAllConnections();
  cernere.close();
  try { trust(false); } catch { /* 入れる前に終わった */ }
  rmSync(work, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 });
}
