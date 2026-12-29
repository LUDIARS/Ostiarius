// Node 版 (server/index.ts) と C++ 版 (ostiarius-native serve) を同じ設定・同じ DB で並べて起動し、同じ手順の要求を
// 送って、応答・外部サービスへの要求・DB の中身を比べる。外部サービス (Cernere・Aedilis・face-sidecar) は偽物。

import { spawn, type ChildProcess } from 'node:child_process';
import { createPrivateKey, createPublicKey, generateKeyPairSync } from 'node:crypto';
import { mkdtempSync, rmSync } from 'node:fs';
import { createServer, request as httpRequest, type IncomingHttpHeaders, type Server } from 'node:http';
import { request as httpsRequest } from 'node:https';
import { createServer as createTcpServer, type AddressInfo } from 'node:net';
import { networkInterfaces, tmpdir } from 'node:os';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import Database from 'better-sqlite3';
import { openDb } from '../../../server/db.ts';
import { Normalizer } from './normalize.ts';
import { ProjectSocket } from './project-socket.ts';

const REPOSITORY = fileURLToPath(new URL('../../../', import.meta.url));
const START_TIMEOUT_MS = 20_000;
const REQUEST_TIMEOUT_MS = 15_000;

export interface UpstreamRequest { method: string; path: string; headers: IncomingHttpHeaders; body: string }
export type UpstreamReply = { status?: number; body?: unknown; raw?: string; headers?: Record<string, string> } | 'drop';
export type UpstreamHandler = (request: UpstreamRequest) => UpstreamReply;

/** 接続元。loopback = 同じホスト、lan(n) = 施設 LAN の n 台目の端末、outside = private でないアドレス。 */
export type Origin = {
  from?: string;
  /** 接続先のアドレス。省けば from と同じ。 */
  to?: string;
};

export interface RequestOptions extends Origin {
  method?: string;
  headers?: Record<string, string>;
  json?: unknown;
  body?: string | Buffer;
  /** 主の待ち受けではなく LAN HTTPS (OSTIARIUS_LAN_HTTPS_PORT) へ送る。 */
  isLanHttps?: boolean;
}

export interface Answer { status: number; headers: IncomingHttpHeaders; bytes: Buffer; json: any }

/** 起動時と定期の同期。要求の途中に割り込むので、要求の記録には入れず background に分ける。 */
const BACKGROUND_PATHS = /^\/(?:v1\/health|api\/auth\/passkey\/export|api\/identity\/face-(?:revocations|consents))(?:\?|$)/;
/** このサービス自身のログインは、期限と再接続の都合で来るので、要求の記録には入れない。 */
const isBackground = (received: UpstreamRequest): boolean =>
  BACKGROUND_PATHS.test(received.path) || (received.path === '/api/auth/login' && received.body.includes('"project_credentials"'));
/** C++ 版だけが、passkey をこの会場の所属者に絞って求める (決めた違い。spec/interface/cernere-passkey-export.md)。 */
export const PASSKEY_EXPORT = '/api/auth/passkey/export';
const IGNORED_HEADERS = new Set(['date', 'connection', 'keep-alive', 'content-length', 'transfer-encoding', 'x-request-id']);

async function freePort(): Promise<number> {
  const probe = createTcpServer();
  await new Promise<void>((resolve) => { probe.listen(0, '127.0.0.1', resolve); });
  const { port } = probe.address() as AddressInfo;
  await new Promise((resolve) => { probe.close(resolve); });
  return port;
}

/** 偽の外部サービス。来た要求を記録し、手順が決めた答えを返す。 */
class Upstream {
  readonly requests: UpstreamRequest[] = [];
  readonly background: UpstreamRequest[] = [];
  readonly project = new ProjectSocket();
  private readonly handlers = new Map<string, UpstreamHandler>();
  private server!: Server;
  port = 0;

  async start(): Promise<void> {
    this.server = createServer((incoming, outgoing) => {
      const chunks: Buffer[] = [];
      incoming.on('data', (chunk: Buffer) => chunks.push(chunk));
      incoming.on('end', () => {
        const received = { method: incoming.method!, path: incoming.url!, headers: incoming.headers, body: Buffer.concat(chunks).toString('latin1') };
        const key = `${received.method} ${received.path.split('?')[0]}`;
        (isBackground(received) ? this.background : this.requests).push(received);
        const reply = this.handlers.get(key)?.(received) ?? { status: 404, body: { error: 'not_found' } };
        if (reply === 'drop') { incoming.socket.destroy(); return; }
        outgoing.writeHead(reply.status ?? 200, { 'content-type': 'application/json', ...reply.headers });
        outgoing.end(reply.raw ?? JSON.stringify(reply.body ?? {}));
      });
    });
    this.server.on('upgrade', (incoming, socket) => this.project.accept(incoming, socket));
    await new Promise<void>((resolve) => { this.server.listen(0, '127.0.0.1', resolve); });
    this.port = (this.server.address() as AddressInfo).port;
  }
  on(route: string, handler: UpstreamHandler): void { this.handlers.set(route, handler); }
  stop(): void { this.project.destroy(); this.server.closeAllConnections(); this.server.close(); }
}

export interface World {
  privateKeyPem: string;
  /** 起動前の DB とデータ置き場へ書く。両方の側に同じものを書くこと。 */
  seed: (db: Database.Database, dataDir: string) => void;
  /** `{port}`・`{lanHttpsPort}`・`{upstream}`・`{data}` は側ごとの値に置き換える。 */
  env: Record<string, string>;
  /** 起動の前に決めておく、外部サービスの答え。 */
  upstream?: Record<string, UpstreamHandler>;
}

/** 片側 (Node 版か C++ 版)。手順はこの型だけを使い、どちらの側かを見ない。 */
export class Side {
  readonly transcript: unknown[] = [];
  readonly upstream = new Upstream();
  readonly dataDir = mkdtempSync(join(tmpdir(), 'ostiarius-parity-'));
  port = 0;
  lanHttpsPort = 0;
  private child?: ChildProcess;
  private output = '';
  /** commands のうち、いま動かしているもの。 */
  private generation = 0;
  private readonly normalizer: Normalizer;

  /** commands は起動する順。2 つ目からは switchServer() で同じデータのまま入れ替わる。 */
  constructor(readonly name: 'node' | 'cpp', private readonly world: World, private readonly commands: ReadonlyArray<readonly string[]>) {
    this.normalizer = new Normalizer(createPublicKey(createPrivateKey(world.privateKeyPem)), () => [
      [this.dataDir, '<data>'], [`:${this.port}`, ':<port>'], [`:${this.lanHttpsPort}`, ':<lan-port>'], [`:${this.upstream.port}`, ':<upstream>'],
    ]);
  }

  get isTls(): boolean { return this.world.env.OSTIARIUS_TLS_MODE === 'required' && !this.world.env.OSTIARIUS_LAN_HTTPS_PORT; }

  async start(): Promise<void> {
    await this.upstream.start();
    for (const [route, handler] of Object.entries(this.world.upstream ?? {})) this.upstream.on(route, handler);
    this.port = await freePort();
    this.lanHttpsPort = await freePort();
    const db = openDb(join(this.dataDir, 'ostiarius.db'));
    this.world.seed(db, this.dataDir);
    // passkey の一覧は synced_at の新しい順。同じ ms に入れた行の並びは決まらないので、1 ms ずつずらす。
    db.exec('UPDATE credentials SET synced_at = synced_at + rowid');
    db.close();
    await this.launch();
  }

  /** 動いているサーバーを (Excubitor の停止と同じく) 強制終了し、同じ port・同じデータで次のサーバーを起動する。 */
  async switchServer(): Promise<void> {
    await this.kill('SIGKILL');
    this.generation += 1;
    this.output += `--- ${this.generation + 1} 番目のサーバー\n`;
    await this.launch();
  }

  private async launch(): Promise<void> {
    const command = this.commands[this.generation]!;
    const logStart = this.output.length;
    const fill = (value: string) => value.replaceAll('{port}', String(this.port)).replaceAll('{lanHttpsPort}', String(this.lanHttpsPort))
      .replaceAll('{upstream}', `http://127.0.0.1:${this.upstream.port}`).replaceAll('{data}', this.dataDir);
    const env = Object.fromEntries(Object.entries(this.world.env).map(([key, value]) => [key, fill(value)]));
    this.child = spawn(command[0]!, command.slice(1), {
      cwd: REPOSITORY,
      env: { PATH: process.env.PATH, SystemRoot: process.env.SystemRoot, TEMP: process.env.TEMP, TMP: process.env.TMP,
        OSTIARIUS_PORT: String(this.port), OSTIARIUS_DATA: this.dataDir, OSTIARIUS_PRIVATE_KEY: this.world.privateKeyPem, ...env },
    });
    const ready = new Promise<void>((resolve, reject) => {
      const timer = setTimeout(() => reject(new Error(`${this.name} が起動しない:\n${this.output}`)), START_TIMEOUT_MS);
      const read = (chunk: Buffer) => {
        this.output += chunk.toString();
        if (this.output.includes('listening on', logStart)) { clearTimeout(timer); resolve(); }
      };
      this.child!.stdout!.on('data', read);
      this.child!.stderr!.on('data', read);
      this.child!.on('exit', (code) => { clearTimeout(timer); reject(new Error(`${this.name} が終わった (${code}):\n${this.output}`)); });
    });
    await ready;
  }

  /** 応答を記録に足さずに返す (手順の都合の要求)。 */
  async send(path: string, options: RequestOptions = {}): Promise<Answer> {
    const isSecure = options.isLanHttps || this.isTls;
    const port = options.isLanHttps ? this.lanHttpsPort : this.port;
    const body = options.json === undefined ? options.body : JSON.stringify(options.json);
    const method = options.method ?? (body === undefined ? 'GET' : 'POST');
    const headers: Record<string, string> = { host: `localhost:${port}`, ...(options.json === undefined ? {} : { 'content-type': 'application/json' }), ...options.headers };
    if (body !== undefined || method === 'POST') headers['content-length'] = String(Buffer.byteLength(body ?? ''));
    const from = options.from ?? '127.0.0.1';
    return new Promise((resolve, reject) => {
      const outgoing = (isSecure ? httpsRequest : httpRequest)({
        host: options.to ?? from, localAddress: from, port, path, method, headers, setHost: false, agent: false, timeout: REQUEST_TIMEOUT_MS,
        ...(isSecure ? { rejectUnauthorized: false } : {}),
      }, (incoming) => {
        const chunks: Buffer[] = [];
        incoming.on('data', (chunk: Buffer) => chunks.push(chunk));
        incoming.on('end', () => {
          const bytes = Buffer.concat(chunks);
          let json: unknown;
          try { json = JSON.parse(bytes.toString('utf8')); } catch { json = undefined; }
          resolve({ status: incoming.statusCode!, headers: incoming.headers, bytes, json });
        });
      });
      outgoing.on('timeout', () => outgoing.destroy(new Error(`${this.name} ${method} ${path}: 応答が無い`)));
      outgoing.on('error', reject);
      outgoing.end(body);
    });
  }

  /** 要求を送り、応答とその間に外部へ出た要求を記録する。 */
  async request(label: string, path: string, options: RequestOptions = {}): Promise<Answer> {
    const at = Date.now();
    const before = this.upstream.requests.length;
    const answer = await this.send(path, options);
    const headers = Object.entries(answer.headers).filter(([name]) => !IGNORED_HEADERS.has(name))
      .map(([name, value]) => [name, this.normalizer.text(String(value), at)]).sort(([a], [b]) => (a! < b! ? -1 : 1));
    this.transcript.push({
      label, status: answer.status, headers,
      body: this.normalizer.body(answer.bytes, String(answer.headers['content-type'] ?? ''), at),
      upstream: this.upstreamSince(before, at),
    });
    return answer;
  }

  private upstreamSince(before: number, at: number): unknown[] {
    return this.upstream.requests.slice(before).map((received) => this.describe(received, at));
  }

  /** ここまでに path へ来た (要求の途中でない) 要求を記録する。 */
  recordRequests(label: string, path: string): void {
    this.transcript.push({ label, upstream: this.upstream.requests.filter((received) => received.path === path).map((received) => this.describe(received, Date.now())) });
  }

  /** passkey の同期の要求。側ごとに決めた形なら同じ印に、外れていれば来たままにする (比べると差になる)。 */
  private pathOf(received: UpstreamRequest): string {
    const expected = this.name === 'cpp' ? `${PASSKEY_EXPORT}?facilityId=${this.world.env.OSTIARIUS_FACILITY_ID}` : PASSKEY_EXPORT;
    return received.path === expected ? '<passkey export>' : received.path;
  }

  private describe(received: UpstreamRequest, at: number): unknown {
    return {
      method: received.method, path: this.normalizer.text(this.pathOf(received), at),
      authorization: this.normalizer.text(received.headers.authorization ?? '', at),
      contentType: (received.headers['content-type'] ?? '').replace(/boundary=.*/, 'boundary=…'),
      body: received.headers['content-type']?.startsWith('application/json')
        ? this.normalizer.value(JSON.parse(received.body), at) : received.body.replace(/^--.*\r\n/gm, '--…\r\n'),
    };
  }

  /** 条件が成り立つまで待つ。 */
  async until(what: string, isDone: () => boolean, timeoutMs = REQUEST_TIMEOUT_MS): Promise<void> {
    for (const deadline = Date.now() + timeoutMs; !isDone();) {
      if (Date.now() > deadline) throw new Error(`${this.name}: ${what} が来ない`);
      await new Promise((resolve) => { setTimeout(resolve, 20); });
    }
  }

  /** 手順が集めた値を、要求ごとに変わる部分を目印に置き換えて記録する。 */
  record(label: string, value: unknown): void {
    this.transcript.push({ label, value: this.normalizer.value(value, Date.now()) });
  }

  /** 起動時と定期の同期で path へ来た count 件目までの要求を待って記録する。 */
  async recordBackground(label: string, path: string, count: number): Promise<void> {
    const found = () => this.upstream.background.filter((received) => received.path.split('?')[0] === path);
    await this.until(`${path} への要求 ${count} 件`, () => found().length >= count);
    this.transcript.push({ label, background: found().slice(0, count).map((received) => this.describe(received, Date.now())) });
  }

  /** DB の表を記録する。 */
  recordRows(label: string, sql: string): void {
    const db = new Database(join(this.dataDir, 'ostiarius.db'), { readonly: true });
    try {
      this.transcript.push({ label, rows: this.normalizer.value(db.prepare(sql).all(), Date.now()) });
    } finally {
      db.close();
    }
  }

  /** DB の件数 (1 列 n の 1 行)。記録はしない。 */
  count(sql: string): number {
    const db = new Database(join(this.dataDir, 'ostiarius.db'), { readonly: true });
    try { return (db.prepare(sql).get() as { n: number }).n; } finally { db.close(); }
  }

  /** 起動ログのうち、指定した行頭のものを記録する。 */
  recordLog(label: string, prefixes: readonly string[]): void {
    const lines = this.output.split(/\r?\n/).filter((line) => prefixes.some((prefix) => line.startsWith(prefix)));
    this.transcript.push({ label, log: lines.map((line) => this.normalizer.text(line, Date.now())) });
  }

  get log(): string { return this.output; }

  private async kill(signal: NodeJS.Signals): Promise<void> {
    this.child?.removeAllListeners('exit');
    if (this.child && this.child.exitCode === null) {
      const exited = new Promise((resolve) => { this.child!.on('exit', resolve); });
      this.child.kill(signal);
      await exited;
    }
  }

  async stop(): Promise<void> {
    await this.kill('SIGTERM');
    this.upstream.stop();
    rmSync(this.dataDir, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 });
  }
}

export interface Scenario {
  name: string;
  world: World;
  /** 施設 LAN の端末役 (lan(n)) を使う。アドレスを渡されていない環境では飛ばす。 */
  needsLan?: boolean;
  /** 会場のインタフェース役を使う。 */
  needsVenue?: boolean;
  /** 切り替えの通し稽古。ずっと Node 版の側と、Node 版 → C++ 版 → Node 版と入れ替える側を比べる。 */
  isSwitch?: boolean;
  run: (side: Side) => Promise<void>;
}

/** 片方だけにある行 (- が Node 版、+ が C++ 版)。 */
function lineDifference(expected = '', actual = ''): string {
  const [left, right] = [expected.split('\n'), actual.split('\n')];
  const lines = [...left.filter((line) => !right.includes(line)).map((line) => `- ${line}`), ...right.filter((line) => !left.includes(line)).map((line) => `+ ${line}`)];
  return lines.length > 0 ? lines.join('\n') : `行の並びか数だけが違う\n- ${left.join(' ')}\n+ ${right.join(' ')}`;
}

/** 1 つの手順を両方の側で同時に動かし、違いを返す。 */
export async function runScenario(scenario: Scenario, binary: string): Promise<string[]> {
  const node = [process.execPath, '--import', 'tsx', 'server/index.ts'];
  const cpp = [binary, 'serve'];
  const sides = [
    new Side('node', scenario.world, scenario.isSwitch ? [node, node, node] : [node]),
    new Side('cpp', scenario.world, scenario.isSwitch ? [node, cpp, node] : [cpp]),
  ];
  try {
    await Promise.all(sides.map(async (side) => { await side.start(); await scenario.run(side); }));
    const [expectedLog, actualLog] = sides.map((side) => side.transcript);
    const differences: string[] = [];
    for (let i = 0; i < Math.max(expectedLog!.length, actualLog!.length); i += 1) {
      const [expected, actual] = [JSON.stringify(expectedLog![i], null, 1), JSON.stringify(actualLog![i], null, 1)];
      if (expected !== actual) differences.push(`${scenario.name} の ${i + 1} 番目 ${JSON.stringify((expectedLog![i] as { label?: string })?.label)}\n${lineDifference(expected, actual)}`);
    }
    console.log(`${differences.length ? 'NG' : 'ok'} - ${scenario.name} (${expectedLog!.length} 件)`);
    if (process.env.PARITY_VERBOSE) console.log(sides[1]!.log);
    return differences;
  } catch (error) {
    throw new Error(`${scenario.name}: ${String(error)}\n--- node log\n${sides[0]!.log}\n--- cpp log\n${sides[1]!.log}`);
  } finally {
    await Promise.all(sides.map((side) => side.stop()));
  }
}

export const newGatewayKey = (): string => generateKeyPairSync('ed25519').privateKey.export({ type: 'pkcs8', format: 'pem' }).toString();

/** 施設 LAN の端末役のアドレス (OSTIARIUS_PARITY_LAN_ADDRESSES、`,` 区切り。このホストに割り当て済みの RFC1918)。 */
export const lanAddresses = (process.env.OSTIARIUS_PARITY_LAN_ADDRESSES ?? '').split(',').filter(Boolean);
export function lan(index: number): string {
  const address = lanAddresses[index];
  if (!address) throw new Error('OSTIARIUS_PARITY_LAN_ADDRESSES が足りない');
  return address;
}
/**
 * 会場のインタフェース役 (OSTIARIUS_PARITY_VENUE = `名前,サーバーのアドレス,同じサブネットの端末のアドレス`)。
 * loopback でないインタフェースに割り当てた RFC1918 のアドレス。
 */
const [venueInterface, venueServer, venueClient] = (process.env.OSTIARIUS_PARITY_VENUE ?? '').split(',');
export const venue = venueInterface && venueServer && venueClient ? { interfaceName: venueInterface, server: venueServer, client: venueClient } : null;
/** private でないこのホストのアドレス。無ければ null。 */
export const outsideAddress = Object.values(networkInterfaces()).flatMap((entries) => entries ?? [])
  .find((entry) => entry.family === 'IPv4' && !entry.internal && !/^(10\.|192\.168\.|172\.(1[6-9]|2\d|3[01])\.|169\.254\.)/.test(entry.address))?.address ?? null;
