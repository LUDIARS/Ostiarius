// 偽の ACME サーバー・Cloudflare API・Excubitor の secret-agent (HTTP 1 つ) と、偽の DNS サーバー (UDP・TCP)。
// ACME の JWS と CSR は中身を開いて確かめ、比べられる形にして記録する。

import { createHash, createPublicKey, randomInt, verify, type webcrypto } from 'node:crypto';
import { createSocket, type Socket } from 'node:dgram';
import { createServer, type IncomingMessage, type Server } from 'node:http';
import { createServer as createTcpServer, type AddressInfo, type Server as TcpServer } from 'node:net';
import { Pkcs10CertificateRequest, type KeyUsagesExtension, type SubjectAlternativeNameExtension } from '@peculiar/x509';

export const HOSTNAME = 'os.lan.venue.test';
export const ZONE = 'venue.test';
export const CERTIFICATE = '-----BEGIN CERTIFICATE-----\nZmFrZQ==\n-----END CERTIFICATE-----\n';
/** 既定のリゾルバ役と、権威サーバー役。 */
const RESOLVER = '127.0.0.1';
const AUTHORITY = '127.0.0.2';
const TOKEN = 'challenge-token';

/** ヘッダの `{base}` はこのサーバーの URL になる。 */
export interface Reply { status?: number; json?: unknown; text?: string; headers?: Record<string, string> }
/** その経路へ来た count 回目 (1 から) の答え。undefined なら既定の答え。 */
export type Route = (count: number, body: any) => Reply | 'drop' | undefined;
export type DnsAnswer = 'nxdomain' | 'servfail' | 'truncated' | string[][] | undefined;
export interface Behavior {
  routes?: Record<string, Route>;
  dns?: (query: { server: 'resolver' | 'authority'; name: string; type: string; count: number; txt: string[]; isTcp: boolean }) => DnsAnswer;
}

const DNS_TYPES: Record<number, string> = { 1: 'A', 2: 'NS', 5: 'CNAME', 6: 'SOA', 16: 'TXT' };
const ALGORITHMS: Record<string, string> = { RS256: 'sha256', ES256: 'sha256', ES384: 'sha384', ES512: 'sha512' };
const decode = (text: string): any => (text ? JSON.parse(Buffer.from(text, 'base64url').toString('utf8')) : '');

export class Fakes {
  readonly requests: unknown[] = [];
  readonly queries: string[] = [];
  /** CSR の公開鍵 (SPKI)。書き出された秘密鍵と合うかを見る。 */
  requestedKey: Buffer | null = null;
  base = '';
  dnsPort = 0;
  private readonly counts = new Map<string, number>();
  private readonly records = new Map<string, any>();
  private readonly nonces = new Set<string>();
  private nonceCount = 0;
  private accountKey: webcrypto.JsonWebKey | null = null;
  private http!: Server;
  private readonly sockets: Socket[] = [];
  private readonly tcp: TcpServer[] = [];

  constructor(private readonly behavior: Behavior) {}

  async start(): Promise<void> {
    this.http = createServer((incoming, outgoing) => {
      const chunks: Buffer[] = [];
      incoming.on('data', (chunk: Buffer) => chunks.push(chunk));
      incoming.on('end', () => {
        const reply = this.answer(incoming, Buffer.concat(chunks).toString('utf8'));
        if (reply === 'drop') { incoming.socket.destroy(); return; }
        const headers = Object.entries({ 'content-type': 'application/json', ...reply.headers }).map(([name, value]) => [name, value.replace('{base}', this.base)]);
        outgoing.writeHead(reply.status ?? 200, Object.fromEntries(headers));
        outgoing.end(incoming.method === 'HEAD' ? undefined : reply.text ?? (reply.json === undefined ? '' : JSON.stringify(reply.json)));
      });
    });
    await new Promise<void>((resolve) => { this.http.listen(0, '127.0.0.1', resolve); });
    this.base = `http://127.0.0.1:${(this.http.address() as AddressInfo).port}`;
    await this.startDns();
  }

  /** 2 つの DNS サーバーは同じ番号の UDP と TCP で待つ。Windows は番号の範囲を UDP か TCP の片方だけ予約することがあり、
   *  OS に選ばせた番号がもう片方で断られるので、自動割り当ての範囲の外から選んで、だめなら選び直す。 */
  private async startDns(): Promise<void> {
    for (let attempt = 1; ; attempt += 1) {
      this.dnsPort = 20_000 + randomInt(20_000);
      try {
        for (const address of [RESOLVER, AUTHORITY]) await this.listenDns(address);
        return;
      } catch (error) {
        this.stopDns();
        if (attempt >= 20) throw error;
      }
    }
  }

  private async listenDns(address: string): Promise<void> {
    const server = address === RESOLVER ? 'resolver' : 'authority';
    const tcp = createTcpServer((socket) => {
      socket.on('error', () => {});
      socket.on('data', (data: Buffer) => {
        const reply = this.resolve(server, data.subarray(2), true);
        socket.end(Buffer.concat([Buffer.from([reply.length >> 8, reply.length & 0xff]), reply]));
      });
    });
    await new Promise<void>((resolve, reject) => { tcp.on('error', reject); tcp.listen(this.dnsPort, address, resolve); });
    this.tcp.push(tcp);
    const udp = createSocket('udp4');
    udp.on('message', (query, from) => { udp.send(this.resolve(server, query, false), from.port, from.address); });
    await new Promise<void>((resolve, reject) => { udp.on('error', reject); udp.bind(this.dnsPort, address, resolve); });
    this.sockets.push(udp);
  }

  stop(): void {
    this.http.closeAllConnections();
    this.http.close();
    this.stopDns();
  }

  private stopDns(): void {
    for (const socket of this.sockets.splice(0)) socket.close();
    for (const server of this.tcp.splice(0)) server.close();
  }

  private count(key: string): number {
    const next = (this.counts.get(key) ?? 0) + 1;
    this.counts.set(key, next);
    return next;
  }

  private newNonce(): string {
    this.nonceCount += 1;
    this.nonces.add(`nonce-${this.nonceCount}`);
    return `nonce-${this.nonceCount}`;
  }

  // --- HTTP ---------------------------------------------------------------------------------------

  private answer(incoming: IncomingMessage, body: string): Reply | 'drop' {
    const path = incoming.url!;
    const key = `${incoming.method} ${path.split('?')[0]}`;
    const isAcme = path.startsWith('/acme/');
    const opened = isAcme && body ? this.open(JSON.parse(body), path) : { log: body ? JSON.parse(body) : '', payload: body ? JSON.parse(body) : '', isFresh: true };
    this.requests.push({ request: `${incoming.method} ${path}`, authorization: incoming.headers.authorization, contentType: incoming.headers['content-type'], body: opened.log });
    if (!opened.isFresh) return { status: 400, json: { type: 'urn:ietf:params:acme:error:badNonce', detail: 'stale' }, headers: { 'replay-nonce': this.newNonce() } };
    const count = this.count(key);
    const reply = this.behavior.routes?.[key]?.(count, opened.payload) ?? (isAcme ? this.acme(key) : this.api(key, opened.payload));
    return reply === 'drop' || !isAcme ? reply : { ...reply, headers: { 'replay-nonce': this.newNonce(), ...reply.headers } };
  }

  /** JWS を開き、署名・nonce・URL・鍵の名乗り方を確かめる。 */
  private open(jws: { protected: string; payload: string; signature: string }, path: string) {
    const header = decode(jws.protected) as { alg: string; url: string; nonce: string; kid?: string; jwk?: webcrypto.JsonWebKey };
    if (header.jwk) this.accountKey = header.jwk;
    const key = createPublicKey({ key: this.accountKey!, format: 'jwk' });
    const isValid = verify(ALGORITHMS[header.alg]!, Buffer.from(`${jws.protected}.${jws.payload}`), { key, dsaEncoding: 'ieee-p1363' }, Buffer.from(jws.signature, 'base64url'));
    const isFresh = this.nonces.delete(header.nonce);
    const payload = decode(jws.payload);
    return {
      payload, isFresh,
      log: {
        fields: Object.keys(jws), header: Object.keys(header), alg: header.alg, isValid, isFresh, isOwnUrl: header.url === this.base + path,
        kid: header.kid?.replace(this.base, ''), jwk: header.jwk && Object.keys(header.jwk), payload: payload?.csr ? { csr: this.describeRequest(payload.csr) } : payload,
      },
    };
  }

  private describeRequest(csr: string): unknown {
    const request = new Pkcs10CertificateRequest(Buffer.from(csr, 'base64url'));
    this.requestedKey = Buffer.from(request.publicKey.rawData);
    const names = request.getExtension('2.5.29.17') as SubjectAlternativeNameExtension | null;
    const usage = request.getExtension('2.5.29.15') as KeyUsagesExtension | null;
    return {
      subject: request.subject, names: names?.names.toJSON(), namesCritical: names?.critical, usage: usage?.usages, usageCritical: usage?.critical,
      extensions: request.extensions.length, key: request.publicKey.algorithm, signature: request.signatureAlgorithm,
    };
  }

  private acme(key: string): Reply {
    const url = (path: string) => `${this.base}/acme/${path}`;
    const challenge = { type: 'dns-01', url: url('challenge/1'), token: TOKEN };
    switch (key) {
      case 'GET /acme/directory': return { json: { newNonce: url('nonce'), newAccount: url('account'), newOrder: url('order') } };
      case 'HEAD /acme/nonce': return {};
      case 'POST /acme/account': return { status: 201, json: { status: 'valid' }, headers: { location: url('account/1') } };
      case 'POST /acme/account/1': return { json: { status: 'valid' } };
      case 'POST /acme/order': return { status: 201, json: { status: 'pending', authorizations: [url('authz/1')], finalize: url('finalize/1') }, headers: { location: url('order/1') } };
      case 'POST /acme/authz/1': return { json: { status: 'pending', identifier: { type: 'dns', value: HOSTNAME }, challenges: [{ type: 'http-01', url: url('challenge/0'), token: 'x' }, challenge] } };
      case 'POST /acme/challenge/1': return { json: { ...challenge, status: this.counts.get(key) === 1 ? 'processing' : 'valid' } };
      case 'POST /acme/finalize/1': case 'POST /acme/order/1': return { json: { status: 'valid', certificate: url('certificate/1') } };
      case 'POST /acme/certificate/1': return { text: CERTIFICATE, headers: { 'content-type': 'application/pem-certificate-chain' } };
      default: return { status: 404, json: { detail: `no route ${key}` } };
    }
  }

  private api(key: string, payload: any): Reply {
    const zone = '/client/v4/zones/zone-1';
    const ok = (result: unknown): Reply => ({ json: { success: true, errors: [], result } });
    if (key === 'GET /client/v4/zones') return ok([{ id: 'other', name: 'other.test' }, { id: 'zone-1', name: ZONE }]);
    if (key === `POST ${zone}/dns_records`) {
      const id = `record-${this.records.size + 1}`;
      this.records.set(id, payload);
      return ok({ id });
    }
    if (key.startsWith(`DELETE ${zone}/dns_records/`)) { this.records.delete(key.split('/').at(-1)!); return ok({}); }
    if (key === 'POST /api/v1/secrets/resolve') return { json: { source: 'vault', secrets: { CLIENT_SECRET: ' cloudflare-token\n' } } };
    return { status: 404, json: { success: false, errors: [{ message: `no route ${key}` }] } };
  }

  /** 置かれた TXT が、名乗った鍵から作った値か。 */
  txtMatchesKey(value: string): boolean {
    const thumbprint = createHash('sha256').update(JSON.stringify(Object.fromEntries(Object.entries(this.accountKey ?? {}).sort()))).digest('base64url');
    return value === createHash('sha256').update(`${TOKEN}.${thumbprint}`).digest('base64url');
  }

  // --- DNS ----------------------------------------------------------------------------------------

  private resolve(server: 'resolver' | 'authority', query: Buffer, isTcp: boolean): Buffer {
    const labels: string[] = [];
    let at = 12;
    for (; query[at]!; at += query[at]! + 1) labels.push(query.toString('latin1', at + 1, at + 1 + query[at]!));
    const name = labels.join('.').toLowerCase();
    const type = DNS_TYPES[query.readUInt16BE(at + 1)] ?? 'other';
    const question = query.subarray(12, at + 5);
    this.queries.push(`${server}${isTcp ? ' (tcp)' : ''} ${name} ${type}`);
    const txt = [...this.records.values()].filter((record) => record.type === 'TXT' && record.name === name).map((record) => record.content as string);
    const answer = this.behavior.dns?.({ server, name, type, count: this.count(`dns ${server} ${name} ${type}`), txt, isTcp }) ?? this.defaultRecords(name, type, txt);
    const flags = answer === 'nxdomain' ? 3 : answer === 'servfail' ? 2 : 0;
    const records = Array.isArray(answer) ? answer : [];
    const header = Buffer.alloc(12);
    query.copy(header, 0, 0, 2);
    header.writeUInt16BE(0x8180 | flags | (answer === 'truncated' ? 0x0200 : 0), 2);
    header.writeUInt16BE(1, 4);
    header.writeUInt16BE(records.length, 6);
    return Buffer.concat([header, question, ...records.map((parts) => this.encodeRecord(type, parts))]);
  }

  private defaultRecords(name: string, type: string, txt: string[]): DnsAnswer {
    if (type === 'TXT') return txt.length > 0 ? txt.map((value) => [value]) : 'nxdomain';
    if (type === 'NS' && name === ZONE) return [[`ns1.${ZONE}`], [`ns2.${ZONE}`]];
    if (type === 'A' && name === `ns1.${ZONE}`) return [[AUTHORITY]];
    if (type === 'SOA' && name === ZONE) return [[`ns1.${ZONE}`, `hostmaster.${ZONE}`]];
    return 'nxdomain';
  }

  private encodeRecord(type: string, parts: string[]): Buffer {
    const encodeName = (name: string) => Buffer.concat([...name.split('.').map((label) => Buffer.from([label.length, ...Buffer.from(label)])), Buffer.from([0])]);
    const data = type === 'A' ? Buffer.from(parts[0]!.split('.').map(Number))
      : type === 'TXT' ? Buffer.concat(parts.map((part) => Buffer.from([part.length, ...Buffer.from(part)])))
        : type === 'SOA' ? Buffer.concat([...parts.map(encodeName), Buffer.alloc(20)]) : encodeName(parts[0]!);
    const number = Number(Object.entries(DNS_TYPES).find(([, label]) => label === type)![0]);
    // 名前は質問への参照。TTL は 0 (どちらの側にも覚えさせない)。
    return Buffer.concat([Buffer.from([0xc0, 12, 0, number, 0, 1, 0, 0, 0, 0, data.length >> 8, data.length & 0xff]), data]);
  }
}
