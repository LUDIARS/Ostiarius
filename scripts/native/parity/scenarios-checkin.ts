// 段4 の前半の経路: 守り (Host・Origin・レート制限・nonce)・出席 (passkey)・kiosk 画面・スマホ近接・簡易チェックイン。

import { upsertCredential } from '../../../server/db.ts';
import { createSoftAuthenticator } from '../../../test/webauthn-soft-authenticator.ts';
import { lan, newGatewayKey, outsideAddress, type Scenario, type Side, type World } from './harness.ts';
import { selfSignedCertificate } from './certificate.ts';

export const FACILITY_ID = '3f8b6f52-6a0f-4c52-9a7d-2b1c8c1f0a11';
export const KIOSK_TOKEN = 'kiosk-shared-token';
export const LAN_HOSTNAME = 'os.venue.test';

export const student = createSoftAuthenticator({ userHandle: 'student-1' });
const stranger = createSoftAuthenticator();

const baseEnv = {
  OSTIARIUS_LAN_ID: 'venue-lan', OSTIARIUS_FACILITY_ID: FACILITY_ID, CERNERE_BASE_URL: '{upstream}', CERNERE_FRONTEND_URL: 'https://auth.example.test',
  CERNERE_SERVICE_TOKEN: 'static-service-token', OSTIARIUS_RP_ID: 'localhost', OSTIARIUS_PWA_ORIGIN: 'http://localhost:{port}',
  OSTIARIUS_KIOSK_TOKEN: KIOSK_TOKEN, OSTIARIUS_FACE_SIDECAR_URL: '{upstream}',
};
export const aedilisEnv = { AEDILIS_BASE_URL: '{upstream}', AEDILIS_GATEWAY_TOKEN: 'aedilis-gateway-token' };

export function world(env: Record<string, string>): World {
  return {
    privateKeyPem: newGatewayKey(),
    env: { ...baseEnv, ...env },
    seed: (db) => {
      upsertCredential(db, { userId: 'student-1', credentialId: student.credentialId, publicKey: student.publicKeyCoseBase64, counter: 0, transports: ['internal', 'hybrid'], roles: ['student'] });
    },
  };
}

export function tlsEnv(): Record<string, string> {
  const { certificate, privateKey } = selfSignedCertificate(LAN_HOSTNAME);
  return { OSTIARIUS_TLS_MODE: 'required', OSTIARIUS_LAN_HOSTNAME: LAN_HOSTNAME, OSTIARIUS_TLS_CERTIFICATE_PEM: certificate, OSTIARIUS_TLS_PRIVATE_KEY_PEM: privateKey };
}

export const JSON_TYPE = { 'content-type': 'application/json' };
export const nonce = async (side: Side, from?: string): Promise<string> => (await side.send('/api/lan/nonce', { method: 'POST', from })).json.nonce as string;
export const recorded = () => ({ body: { ok: true, attendanceId: 'attendance-1', matchedReservation: null } });

async function guards(side: Side): Promise<void> {
  const own = { host: `localhost:${side.port}` };
  await side.request('知らないパス', '/nothing');
  await side.request('末尾スラッシュは別の経路', '/api/location/');
  await side.request('経路にないメソッド', '/api/location', { method: 'DELETE' });
  await side.request('HEAD は GET と同じヘッダ', '/api/location', { method: 'HEAD' });
  await side.request('Host の大文字と 127.0.0.1', '/api/location', { headers: { host: `LOCALHOST:${side.port}` } });
  await side.request('port 省略の Host', '/api/location', { headers: { host: '127.0.0.1' } });
  await side.request('許可外の Host', '/api/location', { headers: { host: 'evil.example' } });
  await side.request('port 違いの Host', '/api/location', { headers: { host: 'localhost:1' } });
  for (const origin of [`http://localhost:${side.port}`, 'http://evil.example', 'null', 'https://auth.example.test']) {
    await side.request(`Origin ${origin.replace(String(side.port), '<port>')}`, '/api/location', { headers: { ...own, origin } });
    await side.request(`preflight ${origin.replace(String(side.port), '<port>')}`, '/checkin/begin', {
      method: 'OPTIONS', headers: { ...own, origin, 'access-control-request-method': 'POST', 'access-control-request-headers': 'content-type' },
    });
  }
  await side.request('別 Host から見た PWA の Origin (CORS)', '/api/location', { headers: { host: `127.0.0.1:${side.port}`, origin: `http://localhost:${side.port}` } });
  await side.request('別 Host から見た PWA の preflight', '/checkin/begin', { method: 'OPTIONS', headers: { host: `127.0.0.1:${side.port}`, origin: `http://localhost:${side.port}` } });
  await side.request('CORS の 404', '/nothing', { headers: { host: `127.0.0.1:${side.port}`, origin: `http://localhost:${side.port}` } });
  await side.request('nonce の発行', '/api/lan/nonce', { method: 'POST' });
  await side.request('nonce なし', '/identity/session', { json: { purpose: 'verify' } });
  await side.request('知らない nonce', '/identity/session', { json: { purpose: 'verify' }, headers: { 'x-ostiarius-nonce': 'unknown' } });
  const used = await nonce(side);
  await side.request('nonce を使う', '/identity/session', { json: { purpose: 'enroll' }, headers: { 'x-ostiarius-nonce': used } });
  await side.request('nonce の使い回し', '/identity/session', { json: { purpose: 'enroll' }, headers: { 'x-ostiarius-nonce': used } });
}

/** パスの正規化。復号・ドットの区切り・二重スラッシュが守りと経路の照合でずれないこと。 */
async function paths(side: Side): Promise<void> {
  for (const path of [
    '/api/./location', '/x/../api/location', '/x/%2e%2E/api/location', '/api/loc%61tion', '/api%2Flocation', '//api/location', '/api//location',
    '/api/location?x=1', '/api/location?', '/api/location;x', '/%zz', '/%E3%81%82', '/%ff', '/kiosk/%2e%2e/api/location', '/..', '/api/location/..',
    '/identity/../kiosk/identity/session/a%2Fb', '/api/location%3F', '/api/location%23',
  ]) await side.request(path, path);
}

async function lanGuards(side: Side): Promise<void> {
  const own = { host: `localhost:${side.port}` };
  await side.request('LAN から location', '/api/location', { from: lan(0) });
  await side.request('LAN から kiosk 画面', '/kiosk', { from: lan(0) });
  await side.request('LAN から共有 token', '/kiosk', { from: lan(0), headers: { ...own, 'x-ostiarius-kiosk': KIOSK_TOKEN } });
  for (const path of ['/identity/staff/begin', '/identity/enroll/start', '/identity/face/frame', '/kiosk/mfa/x/face/frame', '/identity/face-photo/x', '/kiosk/proximity/x/begin', '/checkin/mobile-login', '/checkin/session']) {
    await side.request(`平文 LAN の機微な経路 ${path}`, path, { from: lan(1), method: 'POST' });
    await side.request(`中継ヘッダ付き ${path}`, path, { from: lan(1), method: 'POST', headers: { ...own, 'x-forwarded-for': '10.0.0.1' } });
  }
  await side.request('中継ヘッダ付きの loopback で kiosk', '/kiosk', { headers: { ...own, 'cf-ray': 'x' } });
  if (outsideAddress) await side.request('LAN の外の機微な経路', '/identity/staff/begin', { from: outsideAddress, method: 'POST' });
  for (let i = 0; i < 32; i += 1) await side.request(`レート制限 ${i}`, '/api/lan/nonce', { from: lan(2), method: 'POST' });
  await side.request('別の端末は数えない', '/api/lan/nonce', { from: lan(3), method: 'POST' });
  for (let i = 0; i < 31; i += 1) await side.send('/api/lan/nonce', { method: 'POST' });
  await side.request('loopback は制限しない', '/api/lan/nonce', { method: 'POST' });
}

async function passkey(side: Side): Promise<void> {
  const origin = `http://localhost:${side.port}`;
  side.upstream.on('POST /api/checkin/gateway-verify', recorded);
  const begin = await side.request('begin', '/checkin/begin', { method: 'POST' });
  const response = student.buildAssertion(begin.json.challenge, origin, 'localhost');
  await side.request('finish', '/checkin/finish', { json: { response } });
  await side.request('同じ assertion の再送', '/checkin/finish', { json: { response } });
  for (const [label, body] of [['空', ''], ['JSON でない', '{'], ['null', 'null'], ['response なし', '{}'], ['BOM 付き', '\ufeff{"response":{"id":1}}']] as const) {
    await side.request(`finish: 本文が${label}`, '/checkin/finish', { method: 'POST', body, headers: { ...JSON_TYPE } });
  }
  const other = await side.send('/checkin/begin', { method: 'POST' });
  await side.request('未登録の credential', '/checkin/finish', { json: { response: stranger.buildAssertion(other.json.challenge, origin, 'localhost') } });
  await side.request('別の origin の assertion', '/checkin/finish', { json: { response: student.buildAssertion(other.json.challenge, 'http://evil.example', 'localhost') } });

  // Aedilis の答えごとの結果
  const replies: Array<[string, Parameters<Side['upstream']['on']>[1]]> = [
    ['予約あり', () => ({ body: { ok: true, attendanceId: 'a2', matchedReservation: 'r1' } })],
    ['500', () => ({ status: 500, body: {} })],
    ['JSON でない', () => ({ raw: 'oops' })],
    ['null', () => ({ raw: 'null' })],
    ['形が違う', () => ({ body: { ok: true, attendanceId: '', matchedReservation: null } })],
    ['matchedReservation なし', () => ({ body: { ok: true, attendanceId: 'a3' } })],
    ['リダイレクト', () => ({ status: 302, headers: { location: 'http://127.0.0.1:1/' } })],
    ['切断', () => 'drop'],
  ];
  for (const [label, handler] of replies) {
    side.upstream.on('POST /api/checkin/gateway-verify', handler);
    const next = await side.send('/checkin/begin', { method: 'POST' });
    await side.request(`Aedilis が${label}`, '/checkin/finish', { json: { response: student.buildAssertion(next.json.challenge, origin, 'localhost') } });
  }
  side.recordRows('監査イベントと counter', 'SELECT kind, method, outcome, subject_user, session_id FROM verification_events');
  side.recordRows('counter', 'SELECT counter > 0 AS is_advanced FROM credentials');
}

async function kiosk(side: Side): Promise<void> {
  const origin = `http://localhost:${side.port}`;
  side.upstream.on('POST /api/checkin/gateway-verify', recorded);
  await side.request('kiosk 画面', '/kiosk');
  await side.request('loopback の共有 token', '/kiosk', { headers: { 'x-ostiarius-kiosk': KIOSK_TOKEN } });
  await side.request('違う共有 token', '/kiosk', { headers: { 'x-ostiarius-kiosk': 'wrong' } });
  await side.request('登録用 QR', '/kiosk/identity/passkey/register-hint');
  await side.request('知らないセッションの QR', '/kiosk/passkey-qr/none');
  await side.request('知らないセッション', '/identity/session/none');
  for (const body of ['', '{"purpose":"other"}', '[]', '{"purpose":1}']) {
    await side.request(`session の本文 ${body}`, '/kiosk/identity/session', { method: 'POST', body, headers: { ...JSON_TYPE, 'x-ostiarius-nonce': await nonce(side) } });
  }
  const session = await side.request('session', '/kiosk/identity/session', { json: { purpose: 'verify' }, headers: { 'x-ostiarius-nonce': await nonce(side) } });
  const id = session.json.sessionId as string;
  await side.request('session の状態', `/kiosk/identity/session/${id}`);
  // QR の模様は sessionId で変わるので、形だけを見る。
  const image = await side.send(`/kiosk/passkey-qr/${id}`);
  side.transcript.push({ label: 'QR', status: image.status, type: image.headers['content-type'], cache: image.headers['cache-control'], size: /viewBox="[^"]+"/.exec(image.bytes.toString())?.[0] });
  for (const sessionId of ['', 1, null, 'none']) await side.request(`begin: sessionId ${JSON.stringify(sessionId)}`, '/identity/passkey/begin', { json: { sessionId } });
  await side.request('begin: sessionId なし', '/identity/passkey/begin', { json: {} });
  const begin = await side.request('begin', '/identity/passkey/begin', { json: { sessionId: id } });
  await side.request('finish', '/identity/passkey/finish', { json: { response: student.buildAssertion(begin.json.challenge, origin, 'localhost') } });
  await side.request('確認済みの状態', `/identity/session/${id}`);
  side.recordRows('監査イベント', 'SELECT kind, method, outcome, subject_user, session_id FROM verification_events');
}

async function proximity(side: Side): Promise<void> {
  const origin = `http://localhost:${side.port}`;
  const headers = { ...JSON_TYPE, origin };
  side.upstream.on('POST /api/checkin/gateway-verify', recorded);
  const create = async () => (await side.send('/kiosk/identity/session', { json: { purpose: 'verify' }, headers: { 'x-ostiarius-nonce': await nonce(side) } })).json.sessionId as string;
  await side.request('capabilities', '/kiosk/proximity/capabilities');
  await side.request('capabilities (127.0.0.1)', '/kiosk/proximity/capabilities', { headers: { host: `127.0.0.1:${side.port}` } });
  const id = await create();
  await side.request('Origin なし', `/kiosk/proximity/${id}/begin`, { json: {} });
  await side.request('content-type 違い', `/kiosk/proximity/${id}/begin`, { method: 'POST', body: '{}', headers: { origin, 'content-type': 'text/plain' } });
  await side.request('大きすぎる本文', `/kiosk/proximity/${id}/begin`, { method: 'POST', body: `"${'x'.repeat(32_768)}"`, headers });
  await side.request('知らないセッション', '/kiosk/proximity/none/begin', { json: {}, headers });
  await side.request('知らない操作', `/kiosk/proximity/${id}/other`, { json: {}, headers });
  const begin = await side.request('begin', `/kiosk/proximity/${id}/begin`, { json: {}, headers });
  const response = student.buildAssertion(begin.json.challenge, origin, 'localhost');
  const other = await create();
  await side.request('別のセッションで finish', `/kiosk/proximity/${other}/finish`, { json: { response }, headers });
  const again = await side.send(`/kiosk/proximity/${id}/begin`, { json: {}, headers });
  await side.request('出席の経路では使えない challenge', '/checkin/finish', { json: { response: student.buildAssertion(again.json.challenge, origin, 'localhost') } });
  await side.request('finish', `/kiosk/proximity/${id}/finish`, { json: { response: student.buildAssertion(again.json.challenge, origin, 'localhost') }, headers });
  await side.request('終わったセッション', `/kiosk/proximity/${id}/begin`, { json: {}, headers });
}

async function mobile(side: Side): Promise<void> {
  const from = side.isTls ? lan(4) : undefined;
  await side.request('画面', '/mobile-checkin', { from });
  await side.request('Wi-Fi QR', '/mobile-checkin/wifi-qr.png', { from });
  await side.request('health', '/api/health', { from });
  const login = async (label: string, json: unknown, path = '/checkin/mobile-login', headers: Record<string, string> = {}) =>
    side.request(label, path, { from, json, headers: { 'x-ostiarius-nonce': await nonce(side), ...headers } });
  side.upstream.on('POST /api/checkin/gateway-verify', recorded);
  await login('空の資格情報', { email: '', password: 'x' });
  await login('文字列でない', { email: 1, password: 'x' });
  const account = { email: 'student@example.test', password: 'p"あ' };
  const cernere: Array<[string, Parameters<Side['upstream']['on']>[1]]> = [
    ['成功', () => ({ body: { user: { id: 'user-9' }, accessToken: 'access-1' } })],
    ['認証失敗', () => ({ status: 401, body: { error: 'x' } })],
    ['廃止', () => ({ status: 410, body: { error: 'x' } })],
    ['MFA', () => ({ body: { mfaRequired: true } })],
    ['形が違う', () => ({ body: { user: {}, accessToken: 'access-1' } })],
    ['JSON でない', () => ({ raw: '<html>' })],
    ['切断', () => 'drop'],
  ];
  for (const [label, handler] of cernere) {
    side.upstream.on('POST /api/auth/login', handler);
    await login(`ログイン: ${label}`, account);
  }
  side.upstream.on('POST /api/auth/login', cernere[0]![1]);
  side.upstream.on('POST /api/checkin/gateway-verify', () => ({ status: 503, body: {} }));
  await login('Aedilis が 503', account);
  side.upstream.on('POST /api/checkin/gateway-verify', recorded);
  side.upstream.on('GET /api/auth/me', ({ headers }) => (headers.authorization === 'Bearer good' ? { body: { id: 'user-7' } } : { status: 401, body: {} }));
  const session = '/checkin/session';
  await login('session: token なし', {}, session);
  await login('session: 本文の token', { accessToken: ' good ' }, session);
  await login('session: Bearer', {}, session, { authorization: 'bearer   good' });
  await login('session: 無効な token', {}, session, { authorization: 'Bearer bad' });
  await login('session: Basic は見ない', { accessToken: 'good' }, session, { authorization: 'Basic good' });
  await login('session: ヘッダに書けない token', { accessToken: 'a\nb' }, session);
  side.upstream.on('GET /api/auth/me', () => ({ body: { id: '' } }));
  await login('session: 形が違う', { accessToken: 'good' }, session);
  side.recordRows('監査イベント', 'SELECT kind, method, outcome, subject_user, session_id FROM verification_events');
}

/** TLS の LAN 端末: 共有 token と cookie。 */
async function tlsKiosk(side: Side): Promise<void> {
  const isLanHttps = !side.isTls;
  const port = isLanHttps ? side.lanHttpsPort : side.port;
  const host = `${LAN_HOSTNAME}:${port}`;
  const send = (label: string, path: string, options: Parameters<Side['request']>[2] = {}) =>
    side.request(label, path, { from: lan(5), isLanHttps, ...options, headers: { host, ...options.headers } });
  await send('health', '/api/health');
  await send('公開鍵', '/gateway-public-key');
  await send('token なし', '/kiosk');
  const page = await send('共有 token', '/kiosk', { headers: { 'x-ostiarius-kiosk': KIOSK_TOKEN } });
  const cookie = String(page.headers['set-cookie']).split(';')[0]!;
  await send('cookie で画面', '/kiosk', { headers: { cookie } });
  await send('cookie で kiosk API', '/kiosk/identity/passkey/register-hint', { headers: { cookie } });
  await send('他の cookie も混ざる', '/kiosk/identity/passkey/register-hint', { headers: { cookie: `a=b; ${cookie}; c=d` } });
  await send('違う cookie', '/kiosk', { headers: { cookie: 'ostiarius_kiosk_session=x' } });
  await send('token で API', '/identity/passkey/register-hint', { headers: { 'x-ostiarius-kiosk': KIOSK_TOKEN } });
  await send('capabilities', '/kiosk/proximity/capabilities', { headers: { cookie } });
  if (isLanHttps) {
    await side.request('従来の port は loopback の HTTP', '/api/location');
    await side.request('LAN HTTPS の port の Host', '/api/location', { headers: { host: `localhost:${side.lanHttpsPort}` } });
  }
}

const location = { OSTIARIUS_FACILITY_LAT: '35.681236', OSTIARIUS_FACILITY_LON: '139.767125', OSTIARIUS_FACILITY_RADIUS_M: '150' };
const everything = { ...aedilisEnv, ...location, OSTIARIUS_LEGACY_METHODS: 'session,password', OSTIARIUS_WIFI_SSID: 'Venue;"Wi-Fi"<&>', OSTIARIUS_WIFI_PASSWORD: "p:a,s\\s'" };

export const checkinScenarios = (): Scenario[] => [
  { name: '守り', world: world(location), run: guards },
  { name: 'パスの正規化', world: world(location), run: paths },
  { name: '守り (LAN)', needsLan: true, world: world(everything), run: lanGuards },
  { name: '出席 (passkey)', world: world(aedilisEnv), run: passkey },
  { name: 'kiosk', world: world(aedilisEnv), run: kiosk },
  { name: 'スマホ近接', world: world(aedilisEnv), run: proximity },
  { name: '簡易チェックイン', world: world(everything), run: mobile },
  { name: '簡易チェックイン (設定なし)', world: world({}), run: async (side) => {
    await side.request('画面', '/mobile-checkin');
    await side.request('Wi-Fi QR', '/mobile-checkin/wifi-qr.png');
    await side.request('mobile-login は無い', '/checkin/mobile-login', { json: {}, headers: { 'x-ostiarius-nonce': await nonce(side) } });
    await side.request('位置なし', '/api/location');
    await side.request('health', '/api/health');
    side.upstream.on('GET /v1/health', () => ({ body: { ok: true, modelId: 'model-1' } }));
    await side.request('sidecar あり', '/api/health');
    const begin = await side.send('/checkin/begin', { method: 'POST' });
    await side.request('Aedilis 未設定の出席', '/checkin/finish', { json: { response: student.buildAssertion(begin.json.challenge, `http://localhost:${side.port}`, 'localhost') } });
  } },
  { name: '簡易チェックイン (TLS)', needsLan: true, world: world({ ...everything, ...tlsEnv() }), run: mobile },
  { name: 'TLS の LAN 端末', needsLan: true, world: world({ ...location, ...tlsEnv(), OSTIARIUS_PWA_ORIGIN: `https://${LAN_HOSTNAME}:{port}`, OSTIARIUS_RP_ID: 'venue.test' }), run: tlsKiosk },
  { name: 'LAN HTTPS を別 port に', needsLan: true, world: world({ ...location, ...tlsEnv(), OSTIARIUS_LAN_HTTPS_PORT: '{lanHttpsPort}' }), run: tlsKiosk },
];
