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
