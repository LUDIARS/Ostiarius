// 段6 の手順。mode が tls なら ACME の CLI、lan-dns なら起動時の LAN DNS の更新。

import { generateKeyPairSync } from 'node:crypto';
import { selfSignedCertificate } from '../parity/certificate.ts';
import { HOSTNAME, ZONE, type Behavior, type Reply, type Route } from './fakes.ts';

export interface Scenario extends Behavior {
  name: string;
  mode: 'tls' | 'lan-dns';
  args?: string[];
  /** `{base}` は偽のサーバー、`{dir}` は作業用のディレクトリ。 */
  env: Record<string, string>;
  files?: Record<string, string>;
  interfaces?: Record<string, unknown>;
  /** 通信の失敗の文言は HTTP の実装ごとに違うので、失敗したことだけを比べる。 */
  ignoresError?: boolean;
}

const acmeEnv = {
  OSTIARIUS_LAN_HOSTNAME: HOSTNAME, OSTIARIUS_ACME_EMAIL: 'operator@venue.test', OSTIARIUS_ACME_DIRECTORY: '{base}/acme/directory',
  OSTIARIUS_ACME_ACCOUNT_KEY_PATH: '{dir}/account.key', OSTIARIUS_ACME_OUTPUT_DIR: '{dir}/out', CLOUDFLARE_DNS_API_TOKEN: ' cloudflare-token\n',
};
const rsaKey = () => generateKeyPairSync('rsa', { modulusLength: 2048 }).privateKey.export({ type: 'pkcs8', format: 'pem' }).toString();
const ecKey = (namedCurve: string, type: 'pkcs8' | 'sec1' = 'pkcs8') => generateKeyPairSync('ec', { namedCurve }).privateKey.export({ type, format: 'pem' }).toString();
const always = (reply: Reply | 'drop'): Route => () => reply;
const once = (reply: Reply | 'drop'): Route => (count) => (count === 1 ? reply : undefined);

const issue = (name: string, behavior: Behavior & Partial<Scenario> = {}): Scenario => ({ name: `発行: ${name}`, mode: 'tls', args: ['issue'], env: acmeEnv, ...behavior });

const issuing = (): Scenario[] => [
  issue('新しいアカウント'),
  issue('既にあるアカウント', { files: { 'account.key': rsaKey() }, routes: { 'POST /acme/account': (_, payload) => ({ status: 200, json: payload, headers: { location: '{base}/acme/account/1' } }) } }),
  issue('P-256 のアカウント鍵', { files: { 'account.key': ecKey('P-256') } }),
  issue('P-384 のアカウント鍵', { files: { 'account.key': ecKey('P-384', 'sec1') } }),
  issue('P-521 のアカウント鍵', { files: { 'account.key': ecKey('P-521') } }),
  issue('古い nonce を断られる', { routes: { 'POST /acme/order': once({ status: 400, json: { type: 'urn:ietf:params:acme:error:badNonce' } }) } }),
  issue('nonce をずっと断られる', { routes: { 'POST /acme/order': always({ status: 400, json: { type: 'urn:ietf:params:acme:error:badNonce', detail: 'bad\nnonce' } }) } }),
  issue('503 と 429', { routes: {
    'GET /acme/directory': (count) => (count <= 2 ? { status: 503, text: '' } : undefined),
    'POST /acme/order': once({ status: 429, json: { detail: 'slow down' }, headers: { 'retry-after': '7' } }),
    'HEAD /acme/nonce': (count) => (count === 2 ? { status: 500, headers: { 'retry-after': 'x' } } : undefined),
  } }),
  issue('Retry-After が日付', { routes: { 'POST /acme/order': (count) => (count === 1 ? { status: 429, json: {}, headers: { 'retry-after': new Date(Date.now() - 60_000).toUTCString() } } : undefined) } }),
  issue('503 が続く', { routes: { 'POST /acme/account': always({ status: 503, json: { detail: 'maintenance' } }) } }),
  issue('ディレクトリに届かない', { routes: { 'GET /acme/directory': always('drop') }, ignoresError: true }),
  issue('ディレクトリが 404', { routes: { 'GET /acme/directory': always({ status: 404, json: {} }) } }),
  issue('ディレクトリが空', { routes: { 'GET /acme/directory': always({ text: '' }) } }),
  issue('ディレクトリに経路が無い', { routes: { 'GET /acme/directory': always({ json: { newOrder: 'x' } }) } }),
  issue('nonce が無い', { routes: { 'HEAD /acme/nonce': always({ headers: { 'replay-nonce': '' } }) } }),
  issue('アカウントを断られる', { routes: { 'POST /acme/account': always({ status: 403, json: { type: 'x', detail: 'not\nallowed' } }) } }),
  issue('理由の無い拒否', { routes: { 'POST /acme/account': always({ status: 403, json: { type: 'x' } }) } }),
  issue('JSON でない拒否', { routes: { 'POST /acme/account': always({ status: 403, text: '<html>' }) } }),
  issue('本文の無い拒否', { routes: { 'POST /acme/account': always({ status: 403, text: '' }) } }),
  issue('アカウントの URL が無い', { routes: { 'POST /acme/account': always({ status: 201, json: {} }) } }),
  issue('order の URL が無い', { routes: { 'POST /acme/order': always({ status: 201, json: {} }) } }),
  issue('DNS-01 が無い', { routes: { 'POST /acme/authz/1': always({ json: { identifier: { type: 'dns', value: HOSTNAME }, challenges: [{ type: 'http-01' }] } }) } }),
  issue('challenge が通らない', { routes: { 'POST /acme/challenge/1': (count) => (count > 2 ? { json: { status: 'invalid', error: { detail: 'DNS problem: NXDOMAIN' } } } : undefined) } }),
  issue('challenge が終わらない', { routes: { 'POST /acme/challenge/1': always({ json: { status: 'pending' } }) } }),
  issue('challenge が知らない状態', { routes: { 'POST /acme/challenge/1': always({ json: { status: 'odd' } }) } }),
  issue('order の処理を待つ', { routes: {
    'POST /acme/finalize/1': always({ json: { status: 'processing' } }),
    'POST /acme/order/1': (count) => (count <= 2 ? { json: { status: 'processing' } } : undefined),
  } }),
  issue('order が無効になる', { routes: { 'POST /acme/finalize/1': always({ json: { status: 'processing' } }), 'POST /acme/order/1': always({ json: { status: 'invalid', error: { type: 'x' } } }) }, ignoresError: true }),
  issue('証明書の URL が無い', { routes: { 'POST /acme/finalize/1': always({ json: { status: 'ready' } }) } }),
  issue('CSR を断られる', { routes: { 'POST /acme/finalize/1': always({ status: 403, json: { detail: 'bad csr' } }) } }),
  issue('zone が無い', { routes: { 'GET /client/v4/zones': always({ json: { success: true, result: [] } }) } }),
  issue('Cloudflare が断る', { routes: { 'POST /client/v4/zones/zone-1/dns_records': always({ status: 403, json: { success: false, errors: [{ message: 'no permission' }, {}] } }) } }),
  issue('Cloudflare が JSON を返さない', { routes: { 'GET /client/v4/zones': always({ status: 502, text: '<html>' }) } }),
  issue('Cloudflare が 200 で失敗を返す', { routes: { 'GET /client/v4/zones': always({ json: { success: false } }) } }),
  issue('TXT を消せない', { routes: { 'DELETE /client/v4/zones/zone-1/dns_records/record-1': always({ status: 500, json: { success: false, errors: [] } }) } }),
  issue('権威に遅れて届く', { dns: ({ server, type, count }) => (server === 'authority' && type === 'TXT' && count <= 3 ? 'nxdomain' : undefined) }),
  issue('権威に届かない', { dns: ({ server, type }) => (server === 'authority' && type === 'TXT' ? 'nxdomain' : undefined) }),
  issue('権威サーバーが引けない', { dns: ({ type }) => (type === 'A' ? 'nxdomain' : undefined) }),
  issue('違う TXT が混ざる', { dns: ({ type, count, txt }) => (type === 'TXT' && txt.length > 0 ? [['other'], ...(count > 1 ? [[txt[0]!]] : [])] : undefined) }),
  issue('区切られた TXT', { dns: ({ server, type, txt }) => (server === 'authority' && type === 'TXT' && txt.length > 0 ? [[txt[0]!.slice(0, 20), txt[0]!.slice(20)]] : undefined) }),
  issue('既定のリゾルバに TXT が無い', { dns: ({ server, name, type }) => {
    if (name === `ns2.${ZONE}` && type === 'A') return [['127.0.0.2']];
    return server === 'resolver' && type === 'TXT' ? 'nxdomain' : undefined;
  } }),
  issue('CNAME の先の TXT', { dns: ({ name, type, txt }) => {
    if (type === 'CNAME' && name === `_acme-challenge.${HOSTNAME}`) return [['alias.other.test']];
    return type === 'TXT' && name === 'alias.other.test' ? [['stale'], [txt[0] ?? 'x']] : undefined;
  } }),
  issue('切り詰められた TXT', { dns: ({ server, type, txt, isTcp }) => (server === 'authority' && type === 'TXT' && txt.length > 0 && !isTcp ? 'truncated' : undefined) }),
];

const cli = (name: string, args: string[], env: Record<string, string> = {}): Scenario => ({ name: `CLI: ${name}`, mode: 'tls', args, env: { ...acmeEnv, ...env } });
const { OSTIARIUS_LAN_HOSTNAME: _h, OSTIARIUS_ACME_EMAIL: _e, ...withoutNames } = acmeEnv;

const commandLine = (): Scenario[] => [
  cli('知らない引数', ['issue', '--force', 'x']), cli('値の無い引数', ['issue', '--email']), cli('値が引数に見える', ['issue', '--email', '--hostname']),
  cli('日数が負', ['renew', '--renew-before-days', '-1']), cli('日数が数でない', ['renew'], { OSTIARIUS_ACME_RENEW_BEFORE_DAYS: 'soon' }),
  { ...cli('必要な設定が無い', ['issue']), env: withoutNames }, cli('空白だけの設定', ['issue'], { OSTIARIUS_ACME_EMAIL: ' ' }),
  cli('ラベル 1 つのホスト名', ['issue', '--hostname', 'localhost']),
  cli('日本語の出力先', ['renew', '--output-dir', '{dir}/出力']),
  cli('引数が環境変数に勝つ', ['issue', '--email', 'other@venue.test', '--token', 'other-token', '--hostname', `b.${ZONE}`]),
];

const renewal = (): Scenario[] => {
  const { certificate } = selfSignedCertificate(HOSTNAME);
  const renew = (name: string, days: string, files: Record<string, string>): Scenario => ({ ...cli(`更新 (${name})`, ['renew'], { OSTIARIUS_ACME_RENEW_BEFORE_DAYS: days }), files });
  return [renew('証明書が無い', '30', {}), renew('まだ先', '0', { 'out/fullchain.pem': certificate }), renew('期限が近い', '400', { 'out/fullchain.pem': certificate }),
    renew('読めない証明書', '0', { 'out/fullchain.pem': 'broken' }), renew('空の証明書', '0', { 'out/fullchain.pem': '' }), renew('証明書の列', '0', { 'out/fullchain.pem': `${certificate}${certificate}` })];
};

const { CLOUDFLARE_DNS_API_TOKEN: _t, ...withoutToken } = acmeEnv;
const RESOLVE = 'POST /api/v1/secrets/resolve';
const token = (name: string, env: Record<string, string>, more: Partial<Scenario> = {}): Scenario => ({ name: `token: ${name}`, mode: 'tls', args: ['issue'], env: { ...withoutToken, ...env }, ...more });
const agent = { EXCUBITOR_URL: '{base}', EXCUBITOR_AGENT_TOKEN: ' agent-token ' };
const tokens = (): Scenario[] => [
  token('Excubitor から', agent), token('Excubitor の URL が無い', {}), token('読めない URL', { EXCUBITOR_URL: 'x' }),
  ...['http://192.168.0.1:1', 'ftp://127.0.0.1', 'http://user@127.0.0.1', 'http://127.0.0.1/path', 'http://127.0.0.1/?q', 'http://127.0.0.1/#h', 'http://excubitor.test'].map((url) => token(url, { ...agent, EXCUBITOR_URL: url })),
  token('ファイルの token', { EXCUBITOR_URL: '{base}/', EXCUBITOR_AGENT_TOKEN_PATH: '{dir}/agent.token' }, { files: { 'agent.token': 'file-token\n' } }),
  token('既定の場所に無い', { EXCUBITOR_URL: '{base}', XDG_CONFIG_HOME: '{dir}' }), token('空のファイル', { EXCUBITOR_URL: '{base}', EXCUBITOR_AGENT_TOKEN_PATH: '{dir}/agent.token' }, { files: { 'agent.token': ' ' } }),
  token('断られる', agent, { routes: { [RESOLVE]: always({ status: 401, json: {} }) } }), token('切断', agent, { routes: { [RESOLVE]: always('drop') } }),
  token('転送', agent, { routes: { [RESOLVE]: always({ status: 307, headers: { location: 'http://127.0.0.1:1/' } }) } }),
  ...[{ source: 'env', secrets: { CLIENT_SECRET: 'x' } }, { source: 'vault', secrets: { CLIENT_SECRET: ' ' } }, { source: 'vault', secrets: { CLIENT_SECRET: 5 } }, { source: 'vault' }, null, []]
    .map((json) => token(`受け取れない応答 ${JSON.stringify(json)}`, agent, { routes: { [RESOLVE]: always({ json }) } })),
];

const ZONE_ID = '0123456789abcdef0123456789ABCDEF';
const RECORDS = `/client/v4/zones/${ZONE_ID}/dns_records`;
const lanEnv = { OSTIARIUS_LAN_DNS_MODE: 'cloudflare', OSTIARIUS_LAN_HOSTNAME: ` ${HOSTNAME.toUpperCase()} `, OSTIARIUS_LAN_DNS_ZONE_ID: ZONE_ID, CLOUDFLARE_DNS_API_TOKEN: 'token', OSTIARIUS_LAN_DNS_INTERFACE: 'Wi-Fi 会場' };
const address = (value: string, more: object = {}) => ({ address: value, netmask: '255.255.255.0', family: 'IPv4', mac: '00:00:00:00:00:00', internal: false, cidr: `${value}/24`, ...more });
const interfaces = { lo: [address('127.0.0.1', { internal: true })], 'Wi-Fi 会場': [address('192.168.1.5'), address('fe80::1', { family: 'IPv6', cidr: 'fe80::1/64' })], VPN: [address('10.8.0.2')], double: [address('10.0.0.1'), address('10.0.0.2')], public: [address('203.0.113.5')] };
const record = (more: object = {}) => ({ id: 'record/1', name: HOSTNAME, type: 'A', content: '192.168.1.5', proxied: false, ttl: 300, ...more });
const ok = (result: unknown, more: object = {}): Reply => ({ json: { success: true, result, ...more } });

function lanDns(name: string, existing: unknown[], more: { env?: Record<string, string>; routes?: Record<string, Route>; interfaces?: Record<string, unknown> } = {}): Scenario {
  const routes: Record<string, Route> = {
    [`GET /client/v4/zones/${ZONE_ID}`]: always(ok({ id: ZONE_ID, name: ZONE })), [`GET ${RECORDS}`]: always(ok(existing, { result_info: { total_pages: 1 } })),
    [`POST ${RECORDS}`]: always(ok(record())), [`PATCH ${RECORDS}/record%2F1`]: always(ok(record())), [`GET ${RECORDS}/record%2F1`]: always(ok(record())),
  };
  return { name: `LAN DNS: ${name}`, mode: 'lan-dns', env: { ...lanEnv, ...more.env }, interfaces: more.interfaces ?? interfaces, routes: { ...routes, ...more.routes } };
}

const lan = (): Scenario[] => [
  lanDns('作る', []), lanDns('変える', [record({ content: '10.0.0.9' })]), lanDns('そのまま', [record()]), lanDns('関係ないレコード', [record({ name: 'other' }), record({ type: 'TXT' }), record()]),
  ...[{ type: 'CNAME' }, { type: 'AAAA' }, { proxied: true }, { content: '203.0.113.5' }, { id: '' }].map((more) => lanDns(`食い違い ${JSON.stringify(more)}`, [record({ content: '10.0.0.9', ...more })])),
  lanDns('2 つある', [record(), record({ id: 'b' })]), lanDns('一覧が途中', [], { routes: { [`GET ${RECORDS}`]: always(ok([], { result_info: { total_pages: 2 } })) } }), lanDns('一覧の形が違う', [], { routes: { [`GET ${RECORDS}`]: always(ok({})) } }),
  lanDns('別の zone', [], { routes: { [`GET /client/v4/zones/${ZONE_ID}`]: always(ok({ name: 'other.test' })) } }), lanDns('zone の名前と同じ', [], { env: { OSTIARIUS_LAN_HOSTNAME: ZONE } }),
  lanDns('zone の名前が無い', [], { routes: { [`GET /client/v4/zones/${ZONE_ID}`]: always(ok({})) } }), lanDns('id が無い', [], { routes: { [`POST ${RECORDS}`]: always(ok({})) } }),
  lanDns('読み直すと違う', [], { routes: { [`GET ${RECORDS}/record%2F1`]: always(ok(record({ proxied: true }))) } }),
  ...([['403', { status: 403, json: { success: false, errors: [{ message: 'secret' }] } }], ['JSON でない', { text: '<html>' }], ['success でない', { json: { success: 'true', result: {} } }], ['result が無い', { json: { success: true, result: null } }], ['切断', 'drop'], ['転送', { status: 302, headers: { location: 'http://127.0.0.1:1' } }]] as const)
    .map(([name, reply]) => lanDns(`書き込みで ${name}`, [], { routes: { [`POST ${RECORDS}`]: always(reply as Reply | 'drop') } })),
  ...(['VPN', 'double', 'public', 'lo', 'none'] as const).map((name) => lanDns(`インタフェース ${name}`, [], { env: { OSTIARIUS_LAN_DNS_INTERFACE: name } })),
  lanDns('同じアドレスが 2 度', [], { interfaces: { 'Wi-Fi 会場': [address('192.168.1.5'), address('192.168.1.5')] } }),
  ...Object.entries({ OSTIARIUS_LAN_DNS_MODE: 'auto', OSTIARIUS_LAN_DNS_ZONE_ID: 'x', CLOUDFLARE_DNS_API_TOKEN: ' ', OSTIARIUS_LAN_DNS_INTERFACE: '' }).map(([key, value]) => lanDns(`設定 ${key}=${JSON.stringify(value)}`, [], { env: { [key]: value } })),
  ...['host', '-a.venue.test', 'a-.venue.test', 'a..test', 'a_b.test', `${'a'.repeat(64)}.test`, `${'a.'.repeat(130)}test`, '会場.test', ''].map((host) => lanDns(`ホスト名 ${host.slice(0, 20)} (${host.length})`, [], { env: { OSTIARIUS_LAN_HOSTNAME: host } })),
  lanDns('off', [], { env: { OSTIARIUS_LAN_DNS_MODE: 'off' } }), lanDns('空の mode', [], { env: { OSTIARIUS_LAN_DNS_MODE: '' } }),
];

export const scenarios = (): Scenario[] => [...issuing(), ...commandLine(), ...renewal(), ...tokens(), ...lan()];
