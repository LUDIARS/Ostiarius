// Node 版 (server/acme/cli.ts・server/lan-dns/startup.ts) を、偽のサーバーに向けて動かす側。結果を JSON 1 行で標準出力へ出す。
// Cloudflare の URL・DNS の port・待ち時間・インタフェースだけを差し替える。

import dns from 'node:dns';
import dnsPromises from 'node:dns/promises';
import { syncBuiltinESMExports } from 'node:module';
import os from 'node:os';

const CLOUDFLARE = 'https://api.cloudflare.com';
/** これ以上の待ちは「間を空ける」ためのもの。実際には待たず、時計だけを進める。 */
const SLEEP_MS = 1_000;
/** Node の中 (fetch の時間切れなど) が仕掛けた待ちか。 */
const isInternal = (): boolean => new Error().stack!.split('\n')[3]?.includes('node:internal') ?? false;
const { PROBE_BASE = '', PROBE_DNS_PORT = '', PROBE_INTERFACES } = process.env;
const waits: number[] = [];
let skipped = 0;

const realFetch = globalThis.fetch;
globalThis.fetch = (input, init) => realFetch(String(input).replace(CLOUDFLARE, PROBE_BASE), init);
const realNow = Date.now.bind(Date);
Date.now = () => realNow() + skipped;
const realSetTimeout = globalThis.setTimeout;
globalThis.setTimeout = ((task: () => void, ms = 0, ...rest: []) => {
  if (ms < SLEEP_MS || isInternal()) return realSetTimeout(task, ms, ...rest);
  waits.push(ms);
  skipped += ms;
  return realSetTimeout(task, 0, ...rest);
}) as typeof setTimeout;
dns.setServers([`127.0.0.1:${PROBE_DNS_PORT}`]);
const setServers = dnsPromises.Resolver.prototype.setServers;
dnsPromises.Resolver.prototype.setServers = function patched(servers) { setServers.call(this, servers.map((server) => `${server}:${PROBE_DNS_PORT}`)); };
if (PROBE_INTERFACES) os.networkInterfaces = () => JSON.parse(PROBE_INTERFACES) as ReturnType<typeof os.networkInterfaces>;
syncBuiltinESMExports();

const [mode, ...args] = process.argv.slice(2);
let outcome: { result: string } | { error: string };
try {
  outcome = { result: mode === 'tls' ? await (await import('../../../server/acme/cli.ts')).runCli(args) : await (await import('../../../server/lan-dns/startup.ts')).updateStartupLanDns() };
} catch (error) {
  outcome = { error: (error as Error).message };
}
process.stdout.write(`${JSON.stringify({ ...outcome, waits })}\n`);
process.exit(0);
