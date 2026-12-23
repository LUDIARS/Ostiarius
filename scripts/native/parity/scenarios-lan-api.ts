// 段4 の後半の経路のうち、Cernere の画面や GLab から施設 LAN の Os へ送る API: 現地確認 MFA・会場登録・Cocoiru・自動チェックイン。

import { createHmac, randomBytes } from 'node:crypto';
import { lan, outsideAddress, venue, type RequestOptions, type Scenario, type Side, type UpstreamHandler } from './harness.ts';
import { analyzed, image, multipart, newSession, seen, withFaces } from './scenarios-identity.ts';
import { aedilisEnv, FACILITY_ID, LAN_HOSTNAME, student, tlsEnv, world } from './scenarios-checkin.ts';

const CERNERE_ORIGIN = 'https://auth.example.test';
const newNonce = (): string => randomBytes(32).toString('base64url');

/** CORS と Private Network Access。 */
async function lanApiCors(side: Side, path: string): Promise<void> {
  for (const origin of [undefined, CERNERE_ORIGIN, `http://localhost:${side.port}`, 'http://evil.example']) {
    const headers: Record<string, string> = origin ? { origin } : {};
    const name = origin?.replace(String(side.port), '<port>');
    await side.request(`preflight ${name}`, path, { method: 'OPTIONS', headers: { ...headers, 'access-control-request-method': 'POST', 'access-control-request-headers': 'content-type', 'access-control-request-private-network': 'true' } });
    await side.request(`preflight ${name} (PNA なし)`, path, { method: 'OPTIONS', headers });
    await side.request(`本文なし ${name}`, path, { method: 'POST', headers });
    await side.request(`知らないパス ${name}`, `${path.slice(0, path.lastIndexOf('/'))}/x`, { headers });
  }
  await side.request('接頭辞そのもの', path.slice(0, path.lastIndexOf('/')));
  await side.request('中継ヘッダ', path, { json: { nonce: newNonce() }, headers: { 'cf-connecting-ip': '1.2.3.4' } });
  if (outsideAddress) await side.request('LAN の外', path, { from: outsideAddress, json: { nonce: newNonce() } });
  for (const nonce of [undefined, 1, '', 'short', 'a'.repeat(44), `${'a'.repeat(42)}+`, `${'a'.repeat(42)}\n`]) await side.request(`nonce ${JSON.stringify(nonce)?.slice(0, 12)}`, path, { json: { nonce } });
}

const submitReplies: Array<[string, UpstreamHandler]> = [
  ['固定語彙の拒否', () => ({ status: 409, body: { error: 'nonce_used' } })], ['知らない拒否', () => ({ status: 400, body: { error: 'something_else' } })],
  ['401', () => ({ status: 401, body: {} })], ['403 で固定語彙', () => ({ status: 403, body: { error: 'unknown_kiosk' } })], ['500', () => ({ status: 500, raw: 'x' })],
  ['200 だが accepted でない', () => ({ body: { accepted: 'true' } })], ['JSON でない 200', () => ({ raw: 'x' })], ['切断', () => 'drop'], ['受理', () => ({ body: { accepted: true } })],
];

async function venueRegistration(side: Side): Promise<void> {
  const path = '/api/venue-registration/sessions';
  await lanApiCors(side, path);
  let nonce = '';
  for (const [label, handler] of submitReplies) {
    side.upstream.on('POST /api/auth/venue-registration/attestations', handler);
    nonce = newNonce();
    await side.request(`Cernere が${label}`, path, { json: { nonce, userId: 'x' }, headers: { origin: CERNERE_ORIGIN } });
  }
  await side.request('同じ nonce', path, { json: { nonce } });
}

async function onsiteMfa(side: Side): Promise<void> {
  const path = '/api/mfa/onsite/sessions';
  await lanApiCors(side, path);
  const open = async (label: string, nonce = newNonce()): Promise<string> =>
    (await side.request(label, path, { json: { nonce, operation: 'x' }, headers: { origin: CERNERE_ORIGIN } })).json.sessionId as string;
  const current = (label: string) => side.request(label, '/kiosk/mfa/current');
  const finish = async (label: string, id: string, challenge: string) =>
    side.request(label, `/kiosk/mfa/${id}/passkey/finish`, { json: { response: student.buildAssertion(challenge, `http://localhost:${side.port}`, 'localhost') } });
  await current('確認待ちなし');
  const nonce = newNonce();
  let id = await open('開く', nonce);
  await open('2 件目');
  await open('同じ nonce', nonce);
  await current('確認待ち');
  await side.request('状態', `${path}/${id}`, { headers: { origin: CERNERE_ORIGIN } });
  await side.request('状態: 知らないセッション', `${path}/none`);
  await side.request('状態: 中継ヘッダ', `${path}/${id}`, { headers: { via: 'x' } });
  await side.request('begin: 知らないセッション', '/kiosk/mfa/none/passkey/begin', { method: 'POST' });
  await side.request('finish: 本文なし', `/kiosk/mfa/${id}/passkey/finish`, { method: 'POST' });
  const plain = await side.send('/checkin/begin', { method: 'POST' });
  await finish('finish: 出席の challenge', id, plain.json.challenge as string);
  for (const [label, handler] of submitReplies) {
    side.upstream.on('POST /api/mfa/onsite/attestations', handler);
    const begin = await side.request(`begin (${label})`, `/kiosk/mfa/${id}/passkey/begin`, { method: 'POST' });
    await finish(`finish: Cernere が${label}`, id, begin.json.challenge as string);
    await side.request(`状態 (${label})`, `${path}/${id}`);
    await side.request(`終わった begin (${label})`, `/kiosk/mfa/${id}/passkey/begin`, { method: 'POST' });
    id = await open('次を開く');
  }

  // 顔での確認
  side.upstream.on('POST /v1/analyze', analyzed(seen(1)));
  const frame = (label: string, mfaId: string, identity: string) =>
    side.request(label, `/kiosk/mfa/${mfaId}/face/frame`, multipart([{ name: 'identitySessionId', value: identity }, image('frame')]));
  await frame('顔: 知らない MFA セッション', 'none', 'x');
  await side.request('顔: 本文なし', `/kiosk/mfa/${id}/face/frame`, { method: 'POST' });
  await frame('顔: 知らない identity セッション', id, 'none');
  const identity = await newSession(side);
  for (let i = 0; i < 3; i += 1) await frame(`顔: 一致 ${i + 1}`, id, identity);
  await frame('顔: 終わった後', id, identity);
  id = await open('顔: 次を開く');
  side.upstream.on('POST /v1/analyze', () => 'drop');
  await frame('顔: sidecar が切断', id, await newSession(side));
  side.recordRows('監査イベント', 'SELECT kind, method, outcome, subject_user, session_id FROM verification_events ORDER BY id');
  side.recordRows('outbox', 'SELECT * FROM outbox');
}

const GLAB_SECRET = 'glab-attendance-secret-0123456789abcdef';
const GLAB_ORIGIN = 'https://glab.example.test';

/** 会場のインタフェースに届く、同じサブネットの端末から送る。 */
function onVenue(side: Side) {
  const host = `${LAN_HOSTNAME}:${side.port}`;
  return (label: string, path: string, options: RequestOptions = {}) =>
    side.request(label, path, { from: venue!.client, to: venue!.server, ...options, headers: { host, ...options.headers } });
}

async function automatic(side: Side): Promise<void> {
  const send = onVenue(side);
  const path = '/checkin/automatic';
  const ticket = (patch: Record<string, unknown> = {}, secret = GLAB_SECRET, raw?: string): string => {
    const now = Date.now();
    const payload = Buffer.from(raw ?? JSON.stringify({ purpose: 'glab-facility-attendance', sub: 'student-1', facilityId: FACILITY_ID, lanId: 'venue-lan', nonce: newNonce(), issuedAt: now - 1000, expiresAt: now + 30_000, ...patch })).toString('base64url');
    return `${payload}.${createHmac('sha256', secret).update(payload).digest('base64url')}`;
  };
  await send('preflight', path, { method: 'OPTIONS', headers: { origin: GLAB_ORIGIN } });
  await send('GLab からの要求', path, { json: { challenge: ticket() }, headers: { origin: GLAB_ORIGIN } });
  await send('PWA の origin', path, { json: { challenge: ticket() }, headers: { origin: 'https://pwa.example.test' } });
  await send('本文なし', path, { method: 'POST' });
  await send('challenge が文字列でない', path, { json: { challenge: 1 } });
  const once = ticket();
  await send('1 回目', path, { json: { challenge: once } });
  await send('2 回目', path, { json: { challenge: once } });
  const now = Date.now();
  const wrong: Array<[string, string]> = [
    ['空', ''], ['区切りなし', 'abc'], ['3 つ', `${ticket()}.x`], ['別の鍵', ticket({}, `${GLAB_SECRET}x`)], ['短い署名', ticket().slice(0, -3)], ['長すぎる', `${'a'.repeat(9000)}.b`], ['字母の外', `${ticket()}=`],
    ['用途違い', ticket({ purpose: 'mfa' })], ['別の会場', ticket({ facilityId: 'x' })], ['別の LAN', ticket({ lanId: 'x' })], ['sub なし', ticket({ sub: '' })], ['長い sub', ticket({ sub: 'あ'.repeat(513) })],
    ['短い nonce', ticket({ nonce: 'short' })], ['nonce の字母', ticket({ nonce: 'aaaaaaaaaaaaaaaa+' })], ['期限切れ', ticket({ expiresAt: now - 1 })], ['未来の発行', ticket({ issuedAt: now + 60_000, expiresAt: now + 90_000 })],
    ['長すぎる期限', ticket({ issuedAt: now - 1000, expiresAt: now + 60_000 })], ['文字列の時刻', ticket({ issuedAt: String(now) })], ['JSON でない', ticket({}, GLAB_SECRET, 'x')], ['null', ticket({}, GLAB_SECRET, 'null')], ['配列', ticket({}, GLAB_SECRET, '[]')],
  ];
  for (const [label, challenge] of wrong) await send(`証明: ${label}`, path, { json: { challenge } });
  await send('512 文字の sub', path, { json: { challenge: ticket({ sub: 'あ'.repeat(512) }) } });
  await send('中継ヘッダ', path, { json: { challenge: ticket() }, headers: { 'x-real-ip': '10.0.0.1' } });
  await send('別のインタフェースに届いた', path, { to: venue!.client, from: lan(0), json: { challenge: ticket() } });
  await send('別のサブネットの端末', path, { from: lan(0), json: { challenge: ticket() } });
  await side.request('loopback', path, { json: { challenge: ticket() } });
}

const JSON_HEADERS = { 'content-type': 'application/json' };

async function cocoiru(side: Side): Promise<void> {
  const send = onVenue(side);
  const user = { id: 'member-1', displayName: '会員', email: null, role: 'member' };
  const later = (ms = 600_000): string => new Date(Date.now() + ms).toISOString();
  const metadata = (patch: object = {}): UpstreamHandler => () => ({ body: { projectKey: 'ostiarius', user, expiresAt: later(), ...patch } });
  const healthy = (): void => {
    side.upstream.on('POST /api/auth/login', () => ({ body: { tokenType: 'project', accessToken: 'project-credential', expiresIn: 3600, project: { key: 'ostiarius' } } }));
    side.upstream.on('POST /api/auth/exchange', () => ({ body: { projectToken: 'user-for-project', user } }));
    side.upstream.on('POST /api/auth/service/bind', metadata());
    side.upstream.on('POST /api/auth/service/check', metadata());
    side.upstream.on('POST /api/auth/service/revoke', () => ({ body: { revoked: true } }));
    side.upstream.on('POST /api/auth/service/authorize', () => ({ body: { permit: 'p'.repeat(43), expiresIn: 30, risk: 'important' } }));
    side.upstream.on('POST /api/auth/service/consume', ({ body }) => ({ body: { allowed: true, requestId: (JSON.parse(body) as { requestId: string }).requestId, risk: 'important' } }));
  };
  const exchangePath = '/api/auth/native/exchange';
  const valid = () => ({ code: newNonce(), code_verifier: 'v'.repeat(43) });
  // 起動直後のログインが失敗していても、次の要求で取り直す。
  await send('資格情報を取れない', exchangePath, { json: valid() });
  healthy();
  for (const [label, body] of [['空', ''], ['JSON でない', '{'], ['null', 'null'], ['配列', '[]'], ['文字列', '"x"'], ['余分な欄', JSON.stringify({ ...valid(), x: 1 })], ['短い code', JSON.stringify({ ...valid(), code: 'x' })],
    ['短い verifier', JSON.stringify({ ...valid(), code_verifier: 'x' })], ['verifier の字母', JSON.stringify({ ...valid(), code_verifier: `${'v'.repeat(43)}+` })], ['大きすぎる', JSON.stringify({ x: 'x'.repeat(4096) })]] as const) {
    await send(`exchange: ${label}`, exchangePath, { method: 'POST', body, headers: JSON_HEADERS });
  }
  await send('exchange: content-type なし', exchangePath, { method: 'POST', body: '{}' });
  await send('exchange: content-type の引数', exchangePath, { method: 'POST', body: JSON.stringify(valid()), headers: { 'content-type': ' Application/JSON ; charset=utf-8' } });
  await send('exchange: query', `${exchangePath}?x=1`, { json: valid() });
  await send('exchange: 別の origin', exchangePath, { json: valid(), headers: { origin: `https://${LAN_HOSTNAME}:${side.port}` } });
  await send('exchange: PWA の origin', exchangePath, { json: valid(), headers: { origin: 'https://pwa.example.test' } });
  await send('exchange: 形の違う Bearer', exchangePath, { json: valid(), headers: { authorization: 'Bearer x' } });
  await send('exchange: 中継ヘッダ', exchangePath, { json: valid(), headers: { 'x-forwarded-for': '10.0.0.1' } });
  await send('exchange: 別のサブネット', exchangePath, { from: lan(0), json: valid() });
  const refusals: Array<[string, string, UpstreamHandler]> = [
    ['exchange が 400', 'POST /api/auth/exchange', () => ({ status: 400, body: {} })], ['exchange が 401', 'POST /api/auth/exchange', () => ({ status: 401, body: {} })], ['exchange が 500', 'POST /api/auth/exchange', () => ({ status: 500, body: {} })],
    ['exchange の形が違う', 'POST /api/auth/exchange', () => ({ body: { projectToken: 't', user: { id: 'x' } } })], ['共通 token が混ざる', 'POST /api/auth/exchange', () => ({ body: { projectToken: 't', user, accessToken: 'x' } })],
    ['bind が 403', 'POST /api/auth/service/bind', () => ({ status: 403, body: {} })], ['bind が切断', 'POST /api/auth/service/bind', () => 'drop'], ['bind の利用者が違う', 'POST /api/auth/service/bind', metadata({ user: { ...user, id: 'other' } })],
    ['bind の project が違う', 'POST /api/auth/service/bind', metadata({ projectKey: 'other' })], ['bind の期限が長い', 'POST /api/auth/service/bind', metadata({ expiresAt: later(1_000_000) })],
    ['bind の期限切れ', 'POST /api/auth/service/bind', metadata({ expiresAt: later(-1000) })], ['bind の期限が読めない', 'POST /api/auth/service/bind', metadata({ expiresAt: 'soon' })],
  ];
  for (const [label, route, handler] of refusals) {
    healthy();
    side.upstream.on(route, handler);
    await send(`exchange: ${label}`, exchangePath, { json: valid() });
  }
  side.upstream.on('POST /api/auth/service/revoke', () => ({ body: { revoked: false } }));
  side.upstream.on('POST /api/auth/service/bind', metadata({ projectKey: 'other' }));
  await send('exchange: 片付けも確認できない', exchangePath, { json: valid() });
  healthy();
  const login = async (label: string, headers: Record<string, string> = {}) => (await send(label, exchangePath, { json: valid(), headers })).json.sessionToken as string;
  let bearer = { authorization: `Bearer ${await login('exchange')}` };
  bearer = { authorization: `Bearer ${await login('exchange: 入れ替え', bearer)}` };

  const attest = (label: string, options: RequestOptions = {}) => send(label, '/checkin/cocoiru', { method: 'POST', body: '{}', ...options, headers: { ...JSON_HEADERS, ...bearer, ...options.headers } });
  await attest('出席の証明');
  await attest('出席: Bearer なし', { headers: { authorization: '' } });
  await attest('出席: 知らないセッション', { headers: { authorization: `Bearer ${newNonce()}` } });
  await attest('出席: content-type 違い', { headers: { 'content-type': 'text/plain' } });
  for (const body of ['', '[]', 'null', '{"x":1}', '1']) await attest(`出席: 本文 ${body}`, { body });
  await attest('出席: 空白つきの本文', { body: ' {} ' });
  await attest('出席: 別のサブネット', { from: lan(0) });
  await attest('出席: 別のインタフェース', { to: venue!.client, from: lan(0) });
  const denied: Array<[string, string, UpstreamHandler]> = [
    ['check が 500', 'check', () => ({ status: 500, body: {} })], ['check の役割が変わる', 'check', metadata({ user: { ...user, role: 'admin' } })], ['authorize が 409', 'authorize', () => ({ status: 409, body: {} })],
    ['permit の形が違う', 'authorize', () => ({ body: { permit: 'x', expiresIn: 30, risk: 'important' } })], ['risk が違う', 'authorize', () => ({ body: { permit: 'p'.repeat(43), expiresIn: 30, risk: 'read' } })],
    ['consume が拒否', 'consume', () => ({ body: { allowed: false } })], ['consume の requestId が違う', 'consume', () => ({ body: { allowed: true, requestId: 'x', risk: 'important' } })], ['consume が切断', 'consume', () => 'drop'],
  ];
  for (const [label, action, handler] of denied) {
    healthy();
    side.upstream.on(`POST /api/auth/service/${action}`, handler);
    await attest(`出席: ${label}`);
  }
  healthy();
  side.upstream.on('POST /api/auth/service/check', () => ({ status: 403, body: {} }));
  await attest('出席: check が 403');
  healthy();
  await attest('出席: 拒まれた後');
  bearer = { authorization: `Bearer ${await login('exchange: もう一度')}` };
  side.upstream.on('POST /api/auth/service/check', metadata({ expiresAt: later(800_000) }));
  await attest('出席: 期限が延びる');
  healthy();
  bearer = { authorization: `Bearer ${await login('exchange: 最後')}` };
  await send('logout: Bearer なし', '/api/auth/native/logout', { method: 'POST' });
  await send('logout', '/api/auth/native/logout', { method: 'POST', headers: bearer });
  await send('logout: 2 回目', '/api/auth/native/logout', { method: 'POST', headers: bearer });
  await attest('出席: logout の後');
  side.recordRows('監査イベント', 'SELECT kind, method, outcome, subject_user FROM verification_events ORDER BY id');
}


export const lanApiScenarios = (): Scenario[] => {
  const venueEnv = { ...tlsEnv(), OSTIARIUS_PWA_ORIGIN: 'https://pwa.example.test', OSTIARIUS_RP_ID: 'pwa.example.test', OSTIARIUS_COCOIRU_LAN_INTERFACE: venue?.interfaceName ?? '',
    CERNERE_PROJECT_KEY: 'ostiarius', CERNERE_PROJECT_CLIENT_ID: 'os-client', CERNERE_PROJECT_CLIENT_SECRET: 'os-secret' };
  return [
    { name: '会場登録', world: world({}), run: venueRegistration },
    { name: '現地確認 MFA', world: withFaces(world({ ...aedilisEnv, OSTIARIUS_FACE_CHALLENGE: 'off' })), run: onsiteMfa },
    { name: '自動チェックイン', needsLan: true, needsVenue: true, world: world({ ...venueEnv, CERNERE_PROJECT_KEY: 'ostiarius', OSTIARIUS_GLAB_ATTENDANCE_SECRET: GLAB_SECRET, OSTIARIUS_GLAB_ORIGIN: GLAB_ORIGIN }), run: automatic },
    { name: 'Cocoiru', needsLan: true, needsVenue: true, world: world(venueEnv), run: cocoiru },
  ];
};
