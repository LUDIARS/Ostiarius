// native/tests/fixtures/*.json を Node 版の実装から作り直す (C++ 版の正解)。
//   npx tsx scripts/native/make-fixtures.ts
// Ed25519 は決定的なので、同じ鍵と payload なら C++ 版も同じ token を出す。
// 鍵はテスト専用に毎回生成する使い捨て (本番鍵ではない)。
import { createPrivateKey, createPublicKey, generateKeyPairSync } from 'node:crypto';
import { writeFileSync } from 'node:fs';
import { b64urlEncode, signAttestation, type SignableAttestation } from '../../server/attestation.ts';
import { foreignAttestationPurpose } from '../../server/attestation-purpose-guard.ts';
import { resolveFacilityId } from '../../server/facility-id.ts';
import { resolveFacilityLocation } from '../../server/facility-location.ts';
import { signLocationStatement, type LocationStatementPayload } from '../../server/location-statement.ts';
import { signVenueRegistrationAttestation } from '../../server/venue-registration/attestation.ts';
import { isLoopbackAddress } from '../../server/loopback.ts';
import { createAllowedHostsResolver, isAllowedHost } from '../../server/http-security/host-allowlist.ts';
import { assertOriginAllowlist, resolveAllowedOrigin } from '../../server/http-security/origin-allowlist.ts';
import { hitRateLimit, type RateLimitBuckets } from '../../server/http-security/rate-limit.ts';
import { buildSecurityHeaders } from '../../server/http-security/security-headers.ts';
import { secureContextScript } from '../../server/http-security/secure-context.ts';
import { classifyTransport } from '../../server/http-security/transport.ts';
import { isRateLimitedRoute, isSensitiveRoute, requiresRequestNonce } from '../../server/http-security/lan-routes.ts';
import { resolveTlsConfig } from '../../server/tls-config.ts';
import { resolveLanHttpsPort } from '../../server/lan-https-port.ts';
import { loadConfig } from '../../server/config.ts';

function write(name: string, value: unknown): void {
  writeFileSync(new URL(`../../native/tests/fixtures/${name}`, import.meta.url), `${JSON.stringify(value, null, 2)}\n`);
  console.log(`wrote native/tests/fixtures/${name}`);
}

const { privateKey } = generateKeyPairSync('ed25519');
const privateKeyPem = privateKey.export({ type: 'pkcs8', format: 'pem' }).toString();
const key = createPrivateKey(privateKeyPem);
const publicKeyPem = createPublicKey(key).export({ type: 'spki', format: 'pem' }).toString();
const PLACE = '0b5f3c1e-6a3d-4c1f-9a3e-2f6b8e1d7c40';

// --- 段0: attestation ---------------------------------------------------------------------------
const payloads: SignableAttestation[] = [
  {
    sub: 'user-0001', placeId: PLACE, lanId: 'lan-test-1', nonce: 'q0Zf3xJ8YkWm2Vb7Lr9sTn',
    issuedAt: 1765584000123, method: 'passkey', assurance: 'medium', purpose: 'attendance',
  },
  {
    sub: 'ユーザー\u0007"quote"\\', placeId: PLACE, lanId: 'lan-test-1', nonce: 'n2', issuedAt: 0,
    method: 'face', assurance: 'high', purpose: 'mfa',
  },
  {
    sub: null, placeId: PLACE, lanId: 'lan-test-1', nonce: 'n3', issuedAt: 9007199254740991,
    method: 'lan', assurance: 'network', purpose: 'registration',
  },
];
write('attestation.json', {
  privateKeyPem,
  publicKeyPem,
  cases: payloads.map((payload) => ({ payload, token: signAttestation(payload, key) })),
});

// --- 段1: 位置の宣言・会場登録・purpose guard・施設 ID・会場位置 ---------------------------------
const locations: LocationStatementPayload[] = [
  { lanId: 'lan-test-1', facilityId: PLACE, lat: 35.681236, lon: 139.767125, radiusM: 150, issuedAt: 1765584000123, purpose: 'location' },
  { lanId: 'lan-test-1', facilityId: PLACE, lat: -0.1, lon: -180, radiusM: 1, issuedAt: 0, purpose: 'location' },
  { lanId: 'lan-test-1', facilityId: PLACE, lat: 1e-7, lon: 0.30000000000000004, radiusM: 9007199254740991, issuedAt: 1, purpose: 'location' },
  { lanId: 'lan-test-1', facilityId: PLACE, lat: 90, lon: 123456.789e-3, radiusM: 20, issuedAt: 2, purpose: 'location' },
];
const venue = { placeId: PLACE, lanId: 'lan-test-1', nonce: 'venue-nonce_-AZ09', issuedAt: 1765584000999 };

const body = (value: unknown) => b64urlEncode(Buffer.from(JSON.stringify(value)));
const rawBody = (text: string) => b64urlEncode(Buffer.from(text));
const purposeInputs: Array<{ attestation: string; expected: 'attendance' | 'mfa' | 'registration' }> = [];
for (const expected of ['attendance', 'mfa', 'registration'] as const) {
  for (const attestation of [
    `${body({ purpose: 'attendance' })}.sig`,
    `${body({ purpose: 'mfa' })}.sig`,
    `${body({ purpose: 'registration' })}.sig`,
    `${body({ purpose: 'location' })}.sig`,
    `${body({ sub: 'u' })}.sig`,
    `${body({ purpose: 7 })}.sig`,
    `${body({ purpose: null })}.sig`,
    `${body([1, 2])}.sig`,
    `${rawBody('null')}.sig`,
    `${rawBody('"text"')}.sig`,
    `${rawBody('{broken')}.sig`,
    `${body({ purpose: 'mfa' })}`,
    `${body({ purpose: 'mfa' })}.`,
    `.${body({ purpose: 'mfa' })}`,
    `${body({ purpose: 'mfa' })}..sig`,
    `${body({ purpose: 'mfa' })}.sig.extra`,
    '',
  ]) purposeInputs.push({ attestation, expected });
}

const facilityIds = [
  PLACE, ` ${PLACE.toUpperCase()}\n`, ' ' + PLACE + '　', 'glab-main', '', `${PLACE}0`,
  '0b5f3c1e_6a3d-4c1f-9a3e-2f6b8e1d7c40', '0B5F3C1E-6A3D-4C1F-9A3E-2F6B8E1D7C4G',
];
const facilityId = facilityIds.map((input) => {
  try {
    return { input, output: resolveFacilityId(input) };
  } catch (error) {
    return { input, error: (error as Error).message };
  }
});

const locationEnvs: Array<Record<string, string>> = [
  {},
  { OSTIARIUS_FACILITY_LAT: '35.681236', OSTIARIUS_FACILITY_LON: '139.767125' },
  { OSTIARIUS_FACILITY_LAT: '35.681236', OSTIARIUS_FACILITY_LON: '139.767125', OSTIARIUS_FACILITY_RADIUS_M: '150' },
  { OSTIARIUS_FACILITY_LAT: ' +35. ', OSTIARIUS_FACILITY_LON: '-.5', OSTIARIUS_FACILITY_RADIUS_M: '007' },
  { OSTIARIUS_FACILITY_LAT: '90', OSTIARIUS_FACILITY_LON: '-180', OSTIARIUS_FACILITY_RADIUS_M: '9007199254740991' },
  { OSTIARIUS_FACILITY_LAT: '90.0000001', OSTIARIUS_FACILITY_LON: '0', OSTIARIUS_FACILITY_RADIUS_M: '1' },
  { OSTIARIUS_FACILITY_LAT: '0', OSTIARIUS_FACILITY_LON: '180.5', OSTIARIUS_FACILITY_RADIUS_M: '1' },
  { OSTIARIUS_FACILITY_LAT: '0', OSTIARIUS_FACILITY_LON: '0', OSTIARIUS_FACILITY_RADIUS_M: '0' },
  { OSTIARIUS_FACILITY_LAT: '0', OSTIARIUS_FACILITY_LON: '0', OSTIARIUS_FACILITY_RADIUS_M: '9007199254740992' },
  { OSTIARIUS_FACILITY_LAT: '0', OSTIARIUS_FACILITY_LON: '0', OSTIARIUS_FACILITY_RADIUS_M: '1.5' },
  { OSTIARIUS_FACILITY_LAT: '1e1', OSTIARIUS_FACILITY_LON: '0', OSTIARIUS_FACILITY_RADIUS_M: '1' },
  { OSTIARIUS_FACILITY_LAT: '.', OSTIARIUS_FACILITY_LON: '0', OSTIARIUS_FACILITY_RADIUS_M: '1' },
  { OSTIARIUS_FACILITY_LAT: '0x10', OSTIARIUS_FACILITY_LON: '0', OSTIARIUS_FACILITY_RADIUS_M: '1' },
  { OSTIARIUS_FACILITY_LAT: `0.${'0'.repeat(400)}1`, OSTIARIUS_FACILITY_LON: '-0', OSTIARIUS_FACILITY_RADIUS_M: '1' },
  { OSTIARIUS_FACILITY_LAT: '1'.repeat(400), OSTIARIUS_FACILITY_LON: '0', OSTIARIUS_FACILITY_RADIUS_M: '1' },
  { OSTIARIUS_FACILITY_LAT: '  ', OSTIARIUS_FACILITY_LON: '0', OSTIARIUS_FACILITY_RADIUS_M: '1' },
];
const warn = console.warn;
console.warn = () => {};
const facilityLocation = locationEnvs.map((env) => ({ env, output: resolveFacilityLocation(env) }));
console.warn = warn;

write('stage1.json', {
  privateKeyPem,
  locationStatements: locations.map((payload) => ({ payload, token: signLocationStatement(payload, key) })),
  venueRegistration: { input: venue, token: signVenueRegistrationAttestation(venue, key) },
  foreignPurpose: purposeInputs.map((c) => ({ ...c, output: foreignAttestationPurpose(c.attestation, c.expected) })),
  facilityId,
  facilityLocation,
});

// --- 段1: HTTP の防御判定 (http-security/*) ------------------------------------------------------
function attempt<T>(fn: () => T): { output: T } | { error: string } {
  try {
    return { output: fn() };
  } catch (error) {
    return { error: (error as Error).message };
  }
}

const loopbackInputs = [
  null, '', '127.0.0.1', ' 127.255.0.1 ', '127.0.0.256', '127.0.0', '127.0.0.1.1', '0127.0.0.1', '127.00.000.1',
  '::1', '[::1]', '[::1%lo0]', '::1%eth0', '::ffff:127.0.0.1', '::FFFF:127.1.2.3', '[::ffff:127.0.0.1]',
  '::ffff:10.0.0.1', '10.0.0.1', '192.168.1.5', '0:0:0:0:0:0:0:1', 'localhost', '127.0.0.1 ', ' 127.0.0.1',
  '１２７.0.0.1', '127.0.0.-1', '127.0.0.+1', '127..0.1',
];

const hostAllowed = { names: new Set(['localhost', '127.0.0.1', '[::1]', '192.168.1.5', 'kiosk.lan', 'école.lan']), port: 17590, additionalPorts: [17643] };
const hostInputs = [
  null, '', 'localhost', 'LOCALHOST:17590', 'localhost:17591', 'localhost:17643', 'localhost:', 'localhost:017590',
  ' localhost ', ' localhost', '\tlocalhost:17590\n', '127.0.0.1:17590', '[::1]', '[::1]:17590', '[::1]:x',
  '[::1', '::1', '[]', '[::1]]', '192.168.1.5:17643', '192.168.1.6', 'kiosk.lan', 'KIOSK.LAN:17590', 'kiosk.lan:80',
  'evil.example', 'localhost.evil.example', 'local host', 'localhost:17590:1', 'ÉCOLE.lan', 'école.lan', 'École.lan:17590',
  'localhost :17590',
];

const resolver = createAllowedHostsResolver({
  port: 17590, additionalPorts: [17643], lanHostname: 'Kiosk.LAN', detectAddresses: () => ['192.168.1.5', '10.0.0.7'], now: () => 0,
});

const originList = ['https://pwa.example', 'http://localhost:5173'];
const originInputs = [null, '', '*', 'null', 'https://pwa.example', 'https://pwa.example/', 'HTTPS://pwa.example', 'http://localhost:5173', 'https://evil.example'];
const originEntries = [
  'https://pwa.example', 'http://localhost:5173', 'https://*.example', '*', 'pwa.example', '', 'https://pwa.example/',
  'HTTPS://PWA.example', 'https://pwa.example:443', 'https://pwa.example:8443', 'http://user@pwa.example', 'https://pwa.example?x',
  'http://0x7f.1', 'http://127.0.0.1', 'http://[::1]', 'http://[0:0::1]', 'mailto:x@example', 'file:///tmp', 'https://',
  'http://pwa.example:99999', 'null', 'https://pwa.example#f', 'ws://pwa.example',
];

const rateBuckets: RateLimitBuckets = new Map();
const ratePolicy = { limit: 3, windowMs: 10_000 };
const rateSteps: Array<[string, number]> = [
  ['a', 1000], ['a', 1001], ['a', 2000], ['a', 2500], ['b', 2600], ['a', 9999], ['a', 10_999], ['a', 11_000], ['a', 11_001],
  ['a', 500], ['a', 600], ['a', 700], ['a', 800], ['a', 10_499], ['a', 10_500],
];

const transports = [];
for (const tls of [false, true]) {
  for (const forwarded of [false, true]) {
    for (const remoteAddress of [null, '127.0.0.1', '::1', '192.168.1.9', '::ffff:127.0.0.1']) {
      transports.push({ facts: { tls, forwarded, remoteAddress }, output: classifyTransport({ tls, forwarded, remoteAddress }) });
    }
  }
}

const routePaths = [
  '/', '/api/auth/native/exchange', '/api/auth/native/logout', '/api/auth/native/exchange/', '/kiosk/proximity',
  '/kiosk/proximity/', '/kiosk/proximity/abc/begin', '/kiosk/proximity/abc/finish', '/kiosk/proximity//begin',
  '/kiosk/proximityx', '/identity/face/frame', '/kiosk/identity/face/frame', '/kiosk/mfa/s1/face/frame',
  '/kiosk/mfa//face/frame', '/kiosk/mfa/a/b/face/frame', '/identity/enroll', '/identity/enroll/start', '/identity/enrollment',
  '/identity/face-photo/x', '/identity/review', '/identity/staff/begin', '/identity/staff/finish', '/identity/admin/users',
  '/checkin/mobile-login', '/checkin/session', '/checkin/cocoiru', '/checkin/automatic', '/checkin/begin', '/checkin/finish',
  '/checkin/session/', '/identity/session', '/kiosk/identity/session', '/x/identity/session', '/api/lan/nonce',
  '/api/mfa/onsite/sessions', '/api/venue-registration/sessions', '/identity/passkey/begin', '/kiosk/identity/passkey/finish',
  '/kiosk/mfa/s1/passkey/begin', '/kiosk/mfa/s1/passkey/finish', '/kiosk/mfa/s1/passkey/other', '/api/health', '/Checkin/session',
  '/checkin/session\n',
];
const routes = [];
for (const method of ['POST', 'GET', 'post']) {
  for (const path of routePaths) {
    const c = { req: { method, path } } as never;
    routes.push({ method, path, sensitive: isSensitiveRoute(c), nonce: requiresRequestNonce(c), rateLimited: isRateLimitedRoute(c) });
  }
}

write('http_security.json', {
  loopback: loopbackInputs.map((input) => ({ input, output: isLoopbackAddress(input) })),
  hostAllowed: { names: [...hostAllowed.names], port: hostAllowed.port, additionalPorts: hostAllowed.additionalPorts },
  hosts: hostInputs.map((input) => ({ input, output: isAllowedHost(input ?? undefined, hostAllowed) })),
  resolvedHosts: (() => {
    const value = resolver();
    return { names: [...value.names].sort(), port: value.port, additionalPorts: value.additionalPorts };
  })(),
  originAllowlist: originList,
  origins: originInputs.map((input) => ({ input, output: resolveAllowedOrigin(input ?? undefined, originList) })),
  originEntries: originEntries.map((entry) => ({ entry, ...attempt(() => { assertOriginAllowlist([entry]); return true; }) })),
  rateLimit: { policy: ratePolicy, steps: rateSteps.map(([key, now]) => ({ key, now, output: hitRateLimit(rateBuckets, key, now, ratePolicy) })) },
  securityHeaders: { nonce: 'AbC+/9==', output: Object.entries(buildSecurityHeaders('AbC+/9==')) },
  secureContextScript: secureContextScript(),
  transports,
  routes,
});

// --- 段1: 設定 (config.ts / tls-config.ts / lan-https-port.ts) -----------------------------------
const tlsEnvs: Array<Record<string, string>> = [
  {}, { OSTIARIUS_TLS_MODE: ' off ' }, { OSTIARIUS_TLS_MODE: '' }, { OSTIARIUS_TLS_MODE: 'Required' },
  { OSTIARIUS_TLS_MODE: 'required' },
  { OSTIARIUS_TLS_MODE: 'required', OSTIARIUS_LAN_HOSTNAME: 'kiosk.lan' },
  { OSTIARIUS_TLS_MODE: 'required', OSTIARIUS_TLS_CERTIFICATE_PEM: 'C', OSTIARIUS_TLS_PRIVATE_KEY_PEM: ' K ' },
  { OSTIARIUS_TLS_MODE: 'required', OSTIARIUS_LAN_HOSTNAME: ' Kiosk-1.Venue.example ', OSTIARIUS_TLS_CERTIFICATE_PEM: 'C', OSTIARIUS_TLS_PRIVATE_KEY_PEM: 'K' },
  ...['https://kiosk.lan', 'kiosk.lan:443', 'kiosk.lan/x', '-kiosk.lan', 'kiosk-.lan', 'kiosk..lan', 'kiosk.lan.', '.kiosk', 'a'.repeat(63) + '.lan',
    'a'.repeat(64) + '.lan', `${'a'.repeat(61)}.`.repeat(4) + 'a', `${'a'.repeat(61)}.`.repeat(4) + 'ab', '192.168.1.5', 'xn--cole-9oa.lan', 'école.lan', 'kiosk_1.lan', 'k i.lan']
    .map((host) => ({ OSTIARIUS_TLS_MODE: 'required', OSTIARIUS_LAN_HOSTNAME: host, OSTIARIUS_TLS_CERTIFICATE_PEM: 'C', OSTIARIUS_TLS_PRIVATE_KEY_PEM: 'K' })),
];
const lanPorts: Array<[string | null, number, boolean]> = [
  [null, 17590, false], ['', 17590, true], ['  ', 17590, false], ['17643', 17590, false], ['17643', 17590, true], [' 17643 ', 17590, true],
  ['0', 17590, true], ['65535', 17590, true], ['65536', 17590, true], ['17590', 17590, true], ['017643', 17590, true], ['1e3', 17590, true],
  ['-1', 17590, true], ['443', Number.NaN, true], ['99999999999999999999', 17590, true], ['0000000000443', 17590, true], ['17643', 17643.5, true],
];

const baseEnv: Record<string, string> = {
  OSTIARIUS_DATA: '/srv/ostiarius/data/',
  CERNERE_BASE_URL: 'https://cernere.example/api//',
  OSTIARIUS_LAN_ID: 'lan-test-1',
  OSTIARIUS_FACILITY_ID: ` ${PLACE.toUpperCase()} `,
  OSTIARIUS_RP_ID: 'kiosk.lan',
  OSTIARIUS_PWA_ORIGIN: 'https://PWA.example:443/',
  OSTIARIUS_KIOSK_TOKEN: 'kiosk-token',
  CERNERE_PROJECT_CLIENT_ID: 'client',
  CERNERE_PROJECT_CLIENT_SECRET: 'secret',
};
const without = (...keys: string[]) => Object.fromEntries(Object.entries(baseEnv).filter(([key]) => !keys.includes(key)));
const configEnvs: Array<Record<string, string>> = [
  baseEnv,
  {
    ...baseEnv, OSTIARIUS_DATA: '/srv/a/../b/./data', OSTIARIUS_PORT: ' 0x10 ', CERNERE_FRONTEND_URL: ' http://Login.Cernere.example:80 ',
    OSTIARIUS_FACILITY_LAT: '35.5', OSTIARIUS_FACILITY_LON: '139.5', OSTIARIUS_FACILITY_RADIUS_M: '120', CERNERE_SERVICE_TOKEN: 'tok',
    OSTIARIUS_TLS_MODE: 'required', OSTIARIUS_LAN_HOSTNAME: 'Kiosk.LAN', OSTIARIUS_TLS_CERTIFICATE_PEM: 'CERT', OSTIARIUS_TLS_PRIVATE_KEY_PEM: 'KEY',
    OSTIARIUS_KEY_PATH: '/etc/ostiarius//gateway.key', OSTIARIUS_PRIVATE_KEY: 'PEM', AEDILIS_BASE_URL: 'https://aedilis.example/', AEDILIS_ADMIN_TOKEN: 'adm',
    OSTIARIUS_LABEL: ' Hall A ', OSTIARIUS_SYNC_INTERVAL_MS: '1e3', OSTIARIUS_CHALLENGE_TTL_MS: 'abc', OSTIARIUS_WIFI_SSID: 'venue', OSTIARIUS_WIFI_PASSWORD: 'pw',
    OSTIARIUS_LEGACY_METHODS: ' session, ,password ,', OSTIARIUS_FACE_SIDECAR_URL: 'http://127.0.0.1:9000///', OSTIARIUS_FACE_MATCH_THRESHOLD: '.7',
    OSTIARIUS_FACE_MARGIN: '-0', OSTIARIUS_LIVENESS_THRESHOLD: 'Infinity', OSTIARIUS_FACE_CHALLENGE: 'optional', OSTIARIUS_FACE_TEMPLATE_SOURCE: 'local',
    OSTIARIUS_BACKUP_DIR: '/backup', AEDILIS_GATEWAY_TOKEN: 'gw', OSTIARIUS_STAFF_ROLES: 'Admin', OSTIARIUS_EVENT_RETENTION_DAYS: '30', OSTIARIUS_STAFF_OVERRIDE_DAILY_LIMIT: '',
  },
  { ...baseEnv, OSTIARIUS_FACE_CONSENT_SOURCE: 'cernere', OSTIARIUS_FACE_TEMPLATE_SOURCE: 'local', OSTIARIUS_STAFF_ROLES: ' , ' },
  { ...baseEnv, OSTIARIUS_FACE_CONSENT_SOURCE: 'LOCAL' },
  without('CERNERE_BASE_URL'),
  { ...baseEnv, CERNERE_BASE_URL: '   ' },
  { ...baseEnv, CERNERE_BASE_URL: 'cernere.example' },
  { ...baseEnv, CERNERE_BASE_URL: 'foo:bar' },
  { ...baseEnv, CERNERE_FRONTEND_URL: 'https://login.example/path' },
  { ...baseEnv, CERNERE_FRONTEND_URL: 'not a url' },
  { ...baseEnv, CERNERE_FRONTEND_URL: 'https://u:p@login.example' },
  { ...baseEnv, CERNERE_FRONTEND_URL: 'ftp://login.example' },
  { ...baseEnv, CERNERE_FRONTEND_URL: 'https://login.example/?' },
  { ...baseEnv, CERNERE_FRONTEND_URL: 'https://login.example/#' },
  { ...baseEnv, CERNERE_FRONTEND_URL: 'https://login.example/./' },
  without('OSTIARIUS_LAN_ID'),
  without('OSTIARIUS_FACILITY_ID', 'OSTIARIUS_LAN_ID'),
  { ...baseEnv, OSTIARIUS_FACILITY_ID: 'glab-main' },
  without('OSTIARIUS_RP_ID'),
  without('OSTIARIUS_PWA_ORIGIN'),
  { ...baseEnv, OSTIARIUS_PWA_ORIGIN: 'https://pwa.example/app' },
  { ...baseEnv, OSTIARIUS_TLS_MODE: 'required' },
  without('OSTIARIUS_KIOSK_TOKEN'),
  without('CERNERE_PROJECT_CLIENT_SECRET'),
  { ...without('CERNERE_PROJECT_CLIENT_SECRET', 'CERNERE_PROJECT_CLIENT_ID'), CERNERE_SERVICE_TOKEN: ' tok ' },
  { ...baseEnv, OSTIARIUS_TLS_MODE: 'bogus', OSTIARIUS_KIOSK_TOKEN: '' },
];

function runConfig(env: Record<string, string>): unknown {
  const savedEnv = process.env;
  const savedExit = process.exit;
  const savedError = console.error;
  const savedWarn = console.warn;
  process.env = { ...env };
  let exited: string | null = null;
  console.error = (message: string) => { exited = message; };
  console.warn = () => {};
  process.exit = (() => { throw new Error('__exit__'); }) as never;
  try {
    return { output: JSON.parse(JSON.stringify(loadConfig())) };
  } catch (error) {
    if ((error as Error).message === '__exit__') return { exit: exited };
    return { error: (error as Error).message };
  } finally {
    process.env = savedEnv;
    process.exit = savedExit;
    console.error = savedError;
    console.warn = savedWarn;
  }
}

write('config.json', {
  tls: tlsEnvs.map((env) => ({ env, ...attempt(() => resolveTlsConfig(env)) })),
  lanHttpsPort: lanPorts.map(([value, primaryPort, tlsEnabled]) => ({
    value, primaryPort: Number.isNaN(primaryPort) ? null : primaryPort, tlsEnabled,
    ...attempt(() => resolveLanHttpsPort(value ?? undefined, primaryPort, tlsEnabled)),
  })),
  config: configEnvs.map((env) => ({ env, ...(runConfig(env) as object) })),
});
