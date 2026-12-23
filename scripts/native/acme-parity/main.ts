// 段6: Node 版と C++ 版の ACME の CLI と LAN DNS の更新を、同じ偽のサーバーに向けて動かし、
// 相手が受けた要求の列・DNS の照会・待ち時間・結果・書き出したファイルを比べる。
//
//   npx tsx scripts/native/acme-parity/main.ts <ostiarius_native_acme_probe の実行ファイル> [名前の一部]

import { spawn } from 'node:child_process';
import { createPrivateKey, createPublicKey } from 'node:crypto';
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, statSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { Fakes } from './fakes.ts';
import { scenarios, type Scenario } from './scenarios.ts';

const PARALLEL = 4;
const TIMEOUT_MS = 40_000;
const NODE_SIDE = fileURLToPath(new URL('./node-side.ts', import.meta.url));
const [binary, filter = ''] = process.argv.slice(2);
if (!binary) {
  console.error('usage: main.ts <ostiarius_native_acme_probe> [filter]');
  process.exit(2);
}

function run(command: string[], env: Record<string, string>): Promise<{ stdout: string; stderr: string; code: number | null }> {
  return new Promise((resolve, reject) => {
    const child = spawn(command[0]!, command.slice(1), { env: { PATH: process.env.PATH, SystemRoot: process.env.SystemRoot, ...env }, timeout: TIMEOUT_MS });
    const output = { stdout: '', stderr: '' };
    child.stdout.on('data', (chunk) => { output.stdout += chunk; });
    child.stderr.on('data', (chunk) => { output.stderr += chunk; });
    child.on('error', reject);
    child.on('close', (code) => resolve({ ...output, code }));
  });
}

/** 書き出したファイル。鍵は CSR のものと同じかだけを見る。 */
function describeFiles(dir: string, requestedKey: Buffer | null): unknown {
  const path = (name: string) => join(dir, name);
  const mode = (name: string) => (process.platform === 'win32' ? null : (statSync(path(name)).mode & 0o777).toString(8));
  const files = ['account.key', 'out/fullchain.pem', 'out/privkey.pem', '出力/fullchain.pem'].filter((name) => existsSync(path(name)));
  const isRequestedKey = files.includes('out/privkey.pem') && requestedKey !== null
    && createPublicKey(readFileSync(path('out/privkey.pem'))).export({ type: 'spki', format: 'der' }).equals(requestedKey);
  const { asymmetricKeyType, asymmetricKeyDetails } = files.includes('account.key') ? createPrivateKey(readFileSync(path('account.key'))) : {} as Partial<ReturnType<typeof createPrivateKey>>;
  return {
    modes: files.map((name) => [name, name.endsWith('fullchain.pem') ? null : mode(name)]), isRequestedKey,
    header: files.filter((name) => name.endsWith('.pem')).map((name) => readFileSync(path(name), 'utf8').split('\n')[0]),
    fullchain: files.includes('out/fullchain.pem') ? readFileSync(path('out/fullchain.pem'), 'utf8') : null,
    accountKey: [asymmetricKeyType, asymmetricKeyDetails?.modulusLength, asymmetricKeyDetails?.namedCurve],
  };
}

async function runSide(scenario: Scenario, command: string[]): Promise<unknown> {
  const fakes = new Fakes(scenario);
  const dir = mkdtempSync(join(tmpdir(), 'ostiarius-acme-'));
  try {
    await fakes.start();
    mkdirSync(join(dir, 'out'));
    for (const [name, text] of Object.entries(scenario.files ?? {})) writeFileSync(join(dir, name), text);
    const fill = (value: string) => value.replaceAll('{base}', fakes.base).replaceAll('{dir}', dir);
    const env = Object.fromEntries(Object.entries(scenario.env).map(([key, value]) => [key, fill(value)]));
    const { stdout, stderr, code } = await run([...command, scenario.mode, ...(scenario.args ?? []).map(fill)], {
      ...env, PROBE_BASE: fakes.base, PROBE_DNS_PORT: String(fakes.dnsPort), ...(scenario.interfaces ? { PROBE_INTERFACES: JSON.stringify(scenario.interfaces) } : {}),
    });
    if (code !== 0 || !stdout) throw new Error(`${scenario.name}: 終了コード ${code}\n${stderr}`);
    const outcome = JSON.parse(stdout) as { error?: string };
    if (scenario.ignoresError && outcome.error !== undefined) outcome.error = '<error>';
    const text = JSON.stringify({ outcome, stderr: stderr.replaceAll('\r\n', '\n'), requests: fakes.requests, queries: fakes.queries, files: describeFiles(dir, fakes.requestedKey) }, (key, value) =>
      // TXT の値はアカウントの鍵で変わる。鍵から作った値かだけを残す。
      (key === 'content' && typeof value === 'string' && value.length === 43 ? `<matches key: ${fakes.txtMatchesKey(value)}>` : value), 1);
    return text.replaceAll(fakes.base, '<base>').replaceAll(JSON.stringify(dir).slice(1, -1), '<dir>');
  } finally {
    fakes.stop();
    rmSync(dir, { recursive: true, force: true });
  }
}

const queue = scenarios().filter((scenario) => scenario.name.includes(filter));
if (queue.length === 0) throw new Error('当てはまる手順が無い');
let failures = 0;
await Promise.all(Array.from({ length: PARALLEL }, async () => {
  for (let scenario = queue.shift(); scenario; scenario = queue.shift()) {
    try {
      const [node, cpp] = await Promise.all([runSide(scenario, [process.execPath, '--import', 'tsx', NODE_SIDE]), runSide(scenario, [binary])]) as [string, string];
      const isSame = node === cpp;
      console.log(`${isSame ? 'ok' : 'NG'} - ${scenario.name}: ${node.match(/"(?:result|error)": .*/)?.[0].slice(0, 130)}`);
      if (isSame) continue;
      const [left, right] = [node.split('\n'), cpp.split('\n')];
      console.log([...left.filter((line) => !right.includes(line)).map((line) => `- ${line}`), ...right.filter((line) => !left.includes(line)).map((line) => `+ ${line}`)].join('\n') || `行の並びか数だけが違う\n- ${node}\n+ ${cpp}`);
    } catch (error) {
      console.log(`NG - ${String(error)}`);
    }
    failures += 1;
  }
}));
console.log(failures === 0 ? 'Node 版と C++ 版の記録は同じ' : `違い ${failures} 件`);
process.exitCode = failures === 0 ? 0 : 1;
