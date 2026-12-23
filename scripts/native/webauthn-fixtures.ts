// 段3 (WebAuthn) の正解を Node 版から作る。
//
//   npx tsx scripts/native/webauthn-fixtures.ts fixture            native/tests/fixtures/webauthn.json を作り直す
//   npx tsx scripts/native/webauthn-fixtures.ts check              fixture の入力を Node 版へ掛け直し、答えが同じか確かめる (CI)
//   npx tsx scripts/native/webauthn-fixtures.ts random <seed> <n>  乱数の入力だけの fixture を標準出力へ (手元の大量比較用)
//
// 答えはすべて Node 版が出したもの (@simplewebauthn/server・passkey-checkin.ts)。C++ 側は native/tests/webauthn_test.cpp。
// C++ 版だけが断る入力には `stricter` に理由を書き、Node 版が受けることと C++ 版が断ることの両方を確かめる。
// 鍵は毎回作る使い捨て。
import { createHash, createPrivateKey, generateKeyPairSync, sign, type KeyObject } from 'node:crypto';
import { readFileSync, writeFileSync } from 'node:fs';
import { isDeepStrictEqual } from 'node:util';
import { verifyAuthenticationResponse, type AuthenticationResponseJSON } from '@simplewebauthn/server';
import { CBORTag, type CBORType } from '@levischuck/tiny-cbor';
import { isoBase64URL, isoCBOR, parseAuthenticatorData } from '@simplewebauthn/server/helpers';
import { ChallengeStore } from '../../server/challenge-store.ts';
import type { AttendanceDelivery } from '../../server/attendance-delivery.ts';
import { openDb, upsertCredential } from '../../server/db.ts';
import { makeCheckinRouter } from '../../server/routes/checkin.ts';

const FIXTURE = new URL('../../native/tests/fixtures/webauthn.json', import.meta.url);
const ATTESTATION = new URL('../../native/tests/fixtures/attestation.json', import.meta.url);
const RP_ID = 'cernere.example.test';
const ORIGIN = 'https://pwa.example.test';
const CHALLENGE = 'Y2hhbGxlbmdlLWZvci10aGUtZml4dHVyZS0wMDAwMDE';
const NOW = 1797235200000; // 2026-12-14T08:00:00Z

type Json = unknown;
interface AssertionInput {
  response: Json;
  publicKey: string;
  counter: number;
  challenge: string;
  origin: string;
  rpId: string;
}
interface CredentialSeed { userId: string; credentialId: string; publicKey: string; counter: number; transports: string[] }
interface FinishInput { credentials: CredentialSeed[]; challenges: string[]; body: string; attendance?: AttendanceDelivery }
interface Case<I, O> { name?: string; input: I; output: O; stricter?: string }

// --- Node 版の答え -------------------------------------------------------------------------------
const hex = (bytes: Uint8Array) => Buffer.from(bytes).toString('hex');
const unhex = (text: string) => new Uint8Array(Buffer.from(text, 'hex'));

/** Buffer.from(…, 'base64url') は U+0100 以上の文字があると Node の版で答えが変わる (24.14.1 は下位 8 bit の文字として読み、
 *  22.24・24.24 は読み飛ばす)。版に依らない答えだけを正解にするので、その入力の node は null。 */
function answerBase64(text: string) {
  const isVersionDependent = /[^\0-\xff]/.test(text);
  return { node: isVersionDependent ? null : hex(Buffer.from(text, 'base64url')), hexagon: hex(isoBase64URL.toBuffer(text)), valid: isoBase64URL.isBase64URL(text) };
}

/** NaN の余りの bit を落とす。読んで書き戻した値は、同じ入力でも Node の最適化の具合で変わる。 */
function withoutNanPayload(value: CBORType): CBORType {
  if (typeof value === 'number') return Number.isNaN(value) ? Number.NaN : value;
  if (Array.isArray(value)) return value.map(withoutNanPayload);
  if (value instanceof Map) return new Map([...value].map(([key, entry]) => [key, withoutNanPayload(entry)]));
  return value instanceof CBORTag ? new CBORTag(value.tag, withoutNanPayload(value.value)) : value;
}

function answerCbor(input: string): { encoded: string } | { error: true } {
  try {
    return { encoded: hex(isoCBOR.encode(withoutNanPayload(isoCBOR.decodeFirst(unhex(input))))) };
  } catch {
    return { error: true };
  }
}

function answerAuthenticatorData(input: string) {
  try {
    const { flags, counter } = parseAuthenticatorData(unhex(input));
    return { up: flags.up, uv: flags.uv, be: flags.be, bs: flags.bs, counter };
  } catch {
    return { error: true };
  }
}

/** simplewebauthn の例外の文言 → C++ 版の AssertionFailure。どれにも当たらないものは暗号の段 (鍵か署名) の失敗。 */
const FAILURES: Array<[RegExp, string]> = [
  [/^(Missing credential ID|Credential ID was not base64url-encoded)/, 'credential_id'],
  [/^Unexpected credential type/, 'credential_type'],
  [/^Credential response clientDataJSON was not a string|JSON|^Cannot destructure/, 'client_data'],
  [/^Unexpected authentication response type/, 'ceremony_type'],
  [/^Unexpected authentication response challenge/, 'challenge'],
  [/^Unexpected authentication response origin/, 'origin'],
  [/^Credential response (authenticatorData|signature|userHandle)|reading 'replace'/, 'encoding'],
  [/tokenBinding/, 'token_binding'],
  [/^Authenticator data was|^Leftover bytes|CBOR|^No data|not (supported or )?well formed|Offset is outside|authenticator extensions|not iterable/, 'authenticator_data'],
  [/^Unexpected RP ID hash/, 'rp_id'],
  [/^User not present/, 'user_presence'],
  [/^User verification required/, 'user_verification'],
  [/^Response counter value/, 'counter'],
  [/^Single-device credential/, 'backup_flags'],
];

async function answerAssertion(input: AssertionInput): Promise<{ newCounter: number } | { failure: string }> {
  try {
    const result = await verifyAuthenticationResponse({
      response: input.response as AuthenticationResponseJSON,
      expectedChallenge: input.challenge,
      expectedOrigin: input.origin,
      expectedRPID: input.rpId,
      requireUserVerification: true,
      credential: { id: 'unused', publicKey: new Uint8Array(Buffer.from(input.publicKey, 'base64')), counter: input.counter },
    });
    return result.verified ? { newCounter: result.authenticationInfo.newCounter } : { failure: 'crypto' };
  } catch (error) {
    const message = String((error as Error).message);
    // tokenBinding の文言は "ClientDataJSON" を含むので先に見る。
    if (/tokenBinding/.test(message)) return { failure: 'token_binding' };
    const failure = FAILURES.find(([pattern]) => pattern.test(message))?.[1] ?? 'crypto';
    // CBOR の文言は公開鍵からも出る。authenticatorData が読めていれば公開鍵のほう。
    if (failure !== 'authenticator_data') return { failure };
    const text = (input.response as AuthenticationResponseJSON).response.authenticatorData;
    return { failure: 'error' in answerAuthenticatorData(hex(isoBase64URL.toBuffer(text))) ? failure : 'crypto' };
  }
}

function router(input: FinishInput) {
  const db = openDb(':memory:');
  for (const seed of input.credentials) upsertCredential(db, seed);
  const challenges = new ChallengeStore(120_000);
  for (const challenge of input.challenges) challenges.put(challenge);
  const { privateKeyPem, publicKeyPem } = JSON.parse(readFileSync(ATTESTATION, 'utf8')) as Record<string, string>;
  const app = makeCheckinRouter({
    db, challenges, lanId: 'lan-test-1', facilityId: 'room-101', rpId: RP_ID, pwaOrigin: ORIGIN,
    privateKey: createPrivateKey(privateKeyPem!), publicKeyPem: publicKeyPem!,
    ...(input.attendance ? { sendAttendance: async () => input.attendance! } : {}),
  });
  return { app, db, challenges };
}

/** Date.now を止めて /checkin/finish を呼ぶ。応答と、残った状態 (counter・challenge・監査イベント) を返す。 */
async function answerFinish(input: FinishInput) {
  const realNow = Date.now;
  Date.now = () => NOW;
  try {
    const { app, db, challenges } = router(input);
    const response = await app.request('/checkin/finish', { method: 'POST', headers: { 'content-type': 'application/json' }, body: input.body });
    return {
      status: response.status,
      body: await response.json() as Json,
      counters: (db.prepare('SELECT counter FROM credentials ORDER BY credential_id').all() as Array<{ counter: number }>).map((row) => row.counter),
      remaining: input.challenges.map((challenge) => challenges.consume(challenge)),
      events: db.prepare('SELECT at, kind, method, outcome, subject_user, session_id FROM verification_events ORDER BY id').all() as Json[],
    };
  } finally {
    Date.now = realNow;
  }
}

/** /checkin/begin の応答。challenge は乱数なので形だけ確かめて伏せる。 */
async function answerBegin(credentials: CredentialSeed[]) {
  const { app } = router({ credentials, challenges: [], body: '' });
  const response = await app.request('/checkin/begin', { method: 'POST' });
  const text = await response.text();
  return { status: response.status, body: text.replace(/"challenge":"[A-Za-z0-9_-]{43}"/, '"challenge":"*"') };
}

// --- 入力の材料 ----------------------------------------------------------------------------------
const b64url = (bytes: Uint8Array | string) => Buffer.from(bytes as Uint8Array).toString('base64url');
const sha256 = (bytes: Uint8Array | string) => createHash('sha256').update(bytes).digest();

type CoseMap = Map<number | string, number | string | Uint8Array>;
const cose = (entries: Array<[number | string, number | string | Uint8Array]>) => isoCBOR.encode(new Map(entries) as CoseMap);

interface Authenticator { name: string; key: KeyObject; entries: Array<[number, number | Uint8Array]>; sign(data: Uint8Array): Buffer }

function authenticators(): Authenticator[] {
  const part = (jwk: Record<string, unknown>, name: string) => new Uint8Array(Buffer.from(jwk[name] as string, 'base64url'));
  const ec = generateKeyPairSync('ec', { namedCurve: 'P-256' });
  const ecJwk = ec.publicKey.export({ format: 'jwk' }) as Record<string, unknown>;
  const rsa = generateKeyPairSync('rsa', { modulusLength: 2048 });
  const rsaJwk = rsa.publicKey.export({ format: 'jwk' }) as Record<string, unknown>;
  const ed = generateKeyPairSync('ed25519');
  const edJwk = ed.publicKey.export({ format: 'jwk' }) as Record<string, unknown>;
  return [
    { name: 'ES256', key: ec.privateKey, entries: [[1, 2], [3, -7], [-1, 1], [-2, part(ecJwk, 'x')], [-3, part(ecJwk, 'y')]], sign: (data) => sign('sha256', data, ec.privateKey) },
    { name: 'RS256', key: rsa.privateKey, entries: [[1, 3], [3, -257], [-1, part(rsaJwk, 'n')], [-2, part(rsaJwk, 'e')]], sign: (data) => sign('sha256', data, rsa.privateKey) },
    { name: 'EdDSA', key: ed.privateKey, entries: [[1, 1], [3, -8], [-1, 6], [-2, part(edJwk, 'x')]], sign: (data) => sign(null, data, ed.privateKey) },
  ];
}

interface Shape {
  client?: Record<string, unknown>;
  clientText?: string | Uint8Array;
  rpId?: string;
  flags?: number;
  signCount?: number;
  /** flags の AT / ED の後ろに置くバイト列。 */
  tail?: Uint8Array;
  storedCounter?: number;
  publicKey?: Uint8Array;
  signature?: (signature: Buffer) => Uint8Array;
  /** 署名した後に差し替える項目。 */
  patch?: Record<string, unknown>;
  patchInner?: Record<string, unknown>;
}

const CREDENTIAL_ID = b64url(sha256('credential-1').subarray(0, 20));

function authenticatorData(shape: Shape): Buffer {
  const head = Buffer.alloc(5);
  head[0] = shape.flags ?? 0x05;
  head.writeUInt32BE(shape.signCount ?? 7, 1);
  return Buffer.concat([sha256(shape.rpId ?? RP_ID), head, shape.tail ?? new Uint8Array()]);
}

function assertion(auth: Authenticator, shape: Shape = {}): AssertionInput {
  const clientData = Buffer.from(shape.clientText
    ?? JSON.stringify({ type: 'webauthn.get', challenge: CHALLENGE, origin: ORIGIN, crossOrigin: false, ...shape.client }));
  const authData = authenticatorData(shape);
  const signature = auth.sign(Buffer.concat([authData, sha256(clientData)]));
  return {
    response: {
      id: CREDENTIAL_ID,
      rawId: CREDENTIAL_ID,
      response: {
        clientDataJSON: b64url(clientData),
        authenticatorData: b64url(authData),
        signature: b64url(shape.signature ? shape.signature(signature) : signature),
        ...shape.patchInner,
      },
      clientExtensionResults: {},
      type: 'public-key',
      ...shape.patch,
    },
    publicKey: Buffer.from(shape.publicKey ?? cose(auth.entries)).toString('base64'),
    counter: shape.storedCounter ?? 3,
    challenge: CHALLENGE,
    origin: ORIGIN,
    rpId: RP_ID,
  };
}

/** 3 アルゴリズムのすべてに掛ける成功と失敗。 */
function commonShapes(): Array<[string, Shape]> {
  const flip = (at: number) => (signature: Buffer) => { const out = Buffer.from(signature); out[at < 0 ? out.length + at : at]! ^= 0x01; return out; };
  const key = cose([[1, 2], [3, -7], [-1, 1], [-2, new Uint8Array(32).fill(1)], [-3, new Uint8Array(32).fill(2)]]);
  const attested = (id: Uint8Array, publicKey: Uint8Array) =>
    Buffer.concat([new Uint8Array(16), Uint8Array.of(id.length >> 8, id.length & 0xff), id, publicKey]);
  const extension = isoCBOR.encode(new Map([['uvm', new Map([['a', 1]])], ['credProtect', 2]]) as never);
  return [
    ['ok', {}],
    ['ok: counter 0 のまま', { signCount: 0, storedCounter: 0 }],
    ['ok: counter が初めて付く', { signCount: 1, storedCounter: 0 }],
    ['ok: counter の最大値', { signCount: 0xffffffff }],
    ['ok: BE と BS', { flags: 0x1d }],
    ['ok: BE だけ', { flags: 0x0d }],
    ['ok: 予約ビット', { flags: 0x27 }],
    ['ok: 拡張つき', { flags: 0x85, tail: extension }],
    ['ok: attested credential data つき', { flags: 0x45, tail: attested(new Uint8Array(20), key) }],
    ['ok: 両方つき', { flags: 0xc5, tail: Buffer.concat([attested(new Uint8Array(20), key), extension]) }],
    ['ok: userHandle', { patchInner: { userHandle: 'dXNlci0x' } }],
    ['ok: userHandle が空', { patchInner: { userHandle: '' } }],
    ['ok: tokenBinding', { client: { tokenBinding: { status: 'supported' } } }],
    ['ok: tokenBinding が null', { client: { tokenBinding: null } }],
    ['ok: clientDataJSON の先頭に BOM', { clientText: `\uFEFF${JSON.stringify({ type: 'webauthn.get', challenge: CHALLENGE, origin: ORIGIN })}` }],
    ['clientDataJSON の先頭に BOM が 2 つ', { clientText: `\uFEFF\uFEFF${JSON.stringify({ type: 'webauthn.get', challenge: CHALLENGE, origin: ORIGIN })}` }],
    ['ok: 同じ key が 2 回 (後が勝つ)', { clientText: `{"type":"x","type":"webauthn.get","challenge":"${CHALLENGE}","origin":"${ORIGIN}"}` }],
    ['rpIdHash が違う', { rpId: 'evil.example.test' }],
    ['origin が違う', { client: { origin: 'https://evil.example.test' } }],
    ['origin の末尾に /', { client: { origin: `${ORIGIN}/` } }],
    ['origin が無い', { client: { origin: undefined } }],
    ['challenge が違う', { client: { challenge: 'b3RoZXI' } }],
    ['type が create', { client: { type: 'webauthn.create' } }],
    ['UP が無い', { flags: 0x04 }],
    ['UV が無い', { flags: 0x01 }],
    ['UP も UV も無い', { flags: 0x00 }],
    ['BS だけ立っている', { flags: 0x15 }],
    ['counter が同じ', { signCount: 3 }],
    ['counter が後退', { signCount: 2 }],
    ['counter が 0 に戻る', { signCount: 0 }],
    ['署名の先頭を変える', { signature: flip(0) }],
    ['署名の末尾を変える', { signature: flip(-1) }],
    ['署名が短い', { signature: (s) => s.subarray(0, s.length - 1) }],
    ['署名が空', { signature: () => new Uint8Array() }],
    ['authenticatorData に余り', { tail: Uint8Array.of(0) }],
    ['拡張の後ろに余り', { flags: 0x85, tail: Buffer.concat([extension, Uint8Array.of(0)]) }],
    ['ED なのに拡張が無い', { flags: 0x85 }],
    ['AT なのにデータが無い', { flags: 0x45 }],
    ['拡張が数', { flags: 0x85, tail: Uint8Array.of(0x01) }],
    ['tokenBinding の status が違う', { client: { tokenBinding: { status: 'x' } } }],
    ['tokenBinding が文字列', { client: { tokenBinding: 'present' } }],
    ['clientDataJSON が JSON でない', { clientText: '{' }],
    ['clientDataJSON が null', { clientText: 'null' }],
    ['clientDataJSON が配列', { clientText: '[]' }],
    ['rawId が違う', { patch: { rawId: 'AAAA' } }],
    ['rawId が無い', { patch: { rawId: undefined } }],
    ['id が空', { patch: { id: '', rawId: '' } }],
    ['type が違う', { patch: { type: 'password' } }],
    ['authenticatorData が base64url でない', { patchInner: { authenticatorData: 'AA+/' } }],
    ['authenticatorData が無い', { patchInner: { authenticatorData: undefined } }],
    ['authenticatorData が短い', { patchInner: { authenticatorData: 'AAAA' } }],
    ['clientDataJSON が無い', { patchInner: { clientDataJSON: undefined } }],
    ['userHandle が数', { patchInner: { userHandle: 7 } }],
    ['ok: userHandle が 0', { patchInner: { userHandle: 0 } }],
    ['公開鍵が空', { publicKey: new Uint8Array() }],
    ['公開鍵が map でない', { publicKey: Uint8Array.of(0x01) }],
    ['公開鍵の後ろに余り', { publicKey: Buffer.concat([new Uint8Array(), Uint8Array.of(0xa0), Uint8Array.of(1)]) }],
    ['kty が未知', { publicKey: cose([[1, 9], [3, -7]]) }],
  ];
}

function assertionInputs(): Array<Omit<Case<AssertionInput, never>, 'output'>> {
  const auths = authenticators();
  const out: Array<Omit<Case<AssertionInput, never>, 'output'>> = [];
  for (const auth of auths) {
    for (const [name, shape] of commonShapes()) out.push({ name: `${auth.name} ${name}`, input: assertion(auth, shape) });
    for (const other of auths) {
      if (other !== auth) out.push({ name: `${auth.name} の署名を ${other.name} の鍵で`, input: assertion(auth, { publicKey: cose(other.entries) }) });
    }
    for (let i = 0; i < auth.entries.length; i += 1) {
      out.push({ name: `${auth.name} 公開鍵の項目 ${auth.entries[i]![0]} が無い`, input: assertion(auth, { publicKey: cose(auth.entries.filter((_, at) => at !== i)) }) });
    }
    out.push({ name: `${auth.name} ok: 公開鍵の後ろに余り`, input: assertion(auth, { publicKey: Buffer.concat([cose(auth.entries), Uint8Array.of(0)]) }) });
    out.push({ name: `${auth.name} ok: 公開鍵の項目の順番が違う`, input: assertion(auth, { publicKey: cose([...auth.entries].reverse()) }) });
  }
  const [ec, rsa, ed] = auths as [Authenticator, Authenticator, Authenticator];
  const replace = (auth: Authenticator, label: number, value: number | Uint8Array) =>
    cose(auth.entries.map(([key, old]) => [key, key === label ? value : old]));
  const bytes = (auth: Authenticator, label: number) => auth.entries.find(([key]) => key === label)![1] as Uint8Array;
  const offCurve = Buffer.from(bytes(ec, -3));
  offCurve[31]! ^= 1;
  out.push(
    { name: 'ES256 曲線に乗らない点', input: assertion(ec, { publicKey: replace(ec, -3, offCurve) }) },
    { name: 'ES256 x が 31 byte', input: assertion(ec, { publicKey: replace(ec, -2, bytes(ec, -2).subarray(1)) }) },
    { name: 'EdDSA x が 31 byte', input: assertion(ed, { publicKey: replace(ed, -2, bytes(ed, -2).subarray(1)) }) },
    { name: 'EdDSA crv が違う', input: assertion(ed, { publicKey: replace(ed, -1, 4) }) },
    { name: 'RS256 e が違う', input: assertion(rsa, { publicKey: replace(rsa, -2, Uint8Array.of(3)) }) },
    // 登録設定が作らない組み合わせ。simplewebauthn は alg のハッシュだけを使うので受ける。C++ 版は表にある組だけを受ける。
    { name: 'ES256 の鍵に alg -257', input: assertion(ec, { publicKey: replace(ec, 3, -257) }), stricter: 'EC2 の alg は -7 だけ' },
    // DER でない ECDSA 署名。asn1js は BER として読むので受ける。OpenSSL は DER だけを受ける。
    { name: 'ES256 署名の後ろに余り', input: assertion(ec, { signature: (s) => Buffer.concat([s, Uint8Array.of(0)]) }), stricter: 'ECDSA 署名は DER だけ' },
    { name: 'ES256 署名の長さが長い形', input: assertion(ec, { signature: (s) => Buffer.concat([Uint8Array.of(0x30, 0x81), s.subarray(1)]) }), stricter: 'ECDSA 署名は DER だけ' },
  );
  return out;
}

function base64Texts(random: () => number, count: number): string[] {
  const alphabet = [...'ABCxyz019-_ABCxyz019-_ABCxyz019-_+/=!\n', 'é', 'あ', '😀'];
  const fixed = ['', 'Q', 'QQ', 'QUI', 'QUJD', 'QUJDQ', 'QQ==', 'QUI=', 'QQ=', '=', '==', '=QUJD', 'QU=JD', 'QQ==QUJD', 'QUJD====', 'Q!U!J!D', 'あQUJD', '-_+/', 'QR'];
  return [...fixed, ...Array.from({ length: count }, () =>
    Array.from({ length: Math.floor(random() * 14) }, () => alphabet[Math.floor(random() * alphabet.length)]).join(''))];
}

/** 正しい項目と、わざと崩した項目 (冗長な長さ・足りない中身・重なる key) を混ぜて書く。 */
function randomCbor(random: () => number, depth = 0): number[] {
  const pick = (n: number) => Math.floor(random() * n);
  const length = (major: number, value: number): number[] => {
    const width = value > 0xffff ? 2 : value > 0xff ? 1 : value > 23 ? 0 : -1;
    const wide = random() < 0.06 ? pick(4) : width;
    const at = Math.max(wide, width);
    if (at < 0) return [(major << 5) | value];
    const size = 1 << at;
    const out = [(major << 5) | (24 + at)];
    for (let i = size - 1; i >= 0; i -= 1) out.push(i >= 4 ? 0 : (value >>> (8 * i)) & 0xff);
    return out;
  };
  const text = (value: string) => { const raw = [...Buffer.from(value)]; return [...length(3, raw.length), ...raw]; };
  const texts = ['a', 'uvm', 'credProps', 'é', '😀', '\uFEFFx', ''];
  const key = () => random() < 0.5 ? text(texts[pick(texts.length)]!) : random() < 0.9 ? length(pick(2), pick(6)) : randomCbor(random, depth + 1);
  switch (pick(depth > 3 ? 6 : 10)) {
    case 0: return length(0, [pick(24), pick(256), pick(65536), pick(2 ** 32)][pick(4)]!);
    case 1: return length(1, [pick(24), pick(256), pick(65536), pick(2 ** 32)][pick(4)]!);
    case 2: { const n = pick(30); return [...length(2, random() < 0.1 ? n + pick(5) : n), ...Array.from({ length: n }, () => pick(256))]; }
    case 3: return text(texts[pick(texts.length)]!);
    case 4: return [0xf4 + pick(4)];
    case 5: {
      const width = pick(3);
      const special = [[0x7c, 0], [0x7e, 0], [0xfc, 0], [0x3c, 0]][pick(4)]!;
      if (width === 0) return [0xf9, ...special];
      const buffer = Buffer.alloc(width === 1 ? 4 : 8);
      const value = [1, -1, 0.5, 0.1, 1e300, -0, 3, NaN, Infinity, 2 ** 53, 2 ** 40][pick(11)]!;
      if (width === 1) buffer.writeFloatBE(value === 1e300 ? 2.5 : value); else buffer.writeDoubleBE(value);
      return [width === 1 ? 0xfa : 0xfb, ...buffer];
    }
    case 6: { const n = pick(4); return [...length(4, n), ...Array.from({ length: n }, () => randomCbor(random, depth + 1)).flat()]; }
    case 7:
    case 8: { const n = pick(4); return [...length(5, n), ...Array.from({ length: n }, () => [...key(), ...randomCbor(random, depth + 1)]).flat()]; }
    default: return [...length(6, pick(300)), ...randomCbor(random, depth + 1)];
  }
}

function mutate(random: () => number, bytes: number[]): number[] {
  const out = [...bytes];
  const roll = random();
  if (roll < 0.55 || out.length === 0) return out;
  const at = Math.floor(random() * out.length);
  if (roll < 0.75) out[at] = Math.floor(random() * 256);
  else if (roll < 0.9) out.splice(at);
  else out.push(Math.floor(random() * 256));
  return out;
}

const FIXED_CBOR = [
  '', '1f', '5f', '9f', 'bf', 'ff', 'f8', 'f820', '18', '1817', '1818', '190018', '1a00000018', '1b0000000000000018',
  '1b001fffffffffffff', '1b0020000000000000', '3b001fffffffffffff', '3b0020000000000000', '42aa', '5affffffff', '62f09f', '62c328',
  'a10101', 'a201010102', 'a201010103', 'a2f93c0001', 'a2fa3f8000000101f5', 'a2fb7ff8000000000000f5fa7fc00000f5', 'a1f501', 'a16161', '82', '8201', '9a7fffffff01',
  'c001', 'c0', 'fb7fefffffffffffff', 'fb0000000000000001', 'f97e01', 'fb8000000000000000',
];

function authenticatorDataInputs(random: () => number, count: number): string[] {
  return Array.from({ length: count }, () => {
    const flags = [0x05, 0x85, 0x45, 0xc5, Math.floor(random() * 256)][Math.floor(random() * 5)]!;
    const tail: number[] = [];
    if (flags & 0x40) {
      const id = Math.floor(random() * 24);
      const firefox = random() < 0.15 ? [...Buffer.from('a301634f4b500327206745643235353139215820', 'hex'), ...new Array<number>(32).fill(9)] : null;
      tail.push(...new Array<number>(16).fill(0), 0, id, ...new Array<number>(id).fill(7), ...(firefox ?? randomCbor(random)));
    }
    if (flags & 0x80) tail.push(...randomCbor(random));
    const all = [...new Array<number>(32).fill(1), flags, ...Array.from({ length: 4 }, () => Math.floor(random() * 256)), ...mutate(random, tail)];
    return hex(Uint8Array.from(random() < 0.05 ? all.slice(0, Math.floor(random() * all.length)) : all));
  });
}

function finishInputs(): Array<Omit<Case<FinishInput, never>, 'output'>> {
  const [ec, , ed] = authenticators() as [Authenticator, Authenticator, Authenticator];
  const seed = (auth: Authenticator, over: Partial<CredentialSeed> = {}): CredentialSeed => ({
    userId: 'user-42', credentialId: CREDENTIAL_ID, publicKey: Buffer.from(cose(auth.entries)).toString('base64'), counter: 3, transports: ['internal'], ...over,
  });
  const body = (auth: Authenticator, shape: Shape = {}) => JSON.stringify({ response: assertion(auth, shape).response });
  const base = { credentials: [seed(ec)], challenges: [CHALLENGE] };
  const raw = (shape: Shape) => (assertion(ec, shape).response as { response: { clientDataJSON: string } }).response.clientDataJSON;
  return [
    { name: 'ok', input: { ...base, body: body(ec) } },
    { name: 'ok EdDSA', input: { ...base, credentials: [seed(ed)], body: body(ed) } },
    { name: 'ok: counter 0 は書かない', input: { ...base, credentials: [seed(ec, { counter: 0 })], body: body(ec, { signCount: 0 }) } },
    { name: 'ok: 送信まで', input: { ...base, body: body(ec), attendance: { status: 'recorded', attendanceId: 'a-1', matchedReservation: null } } },
    { name: 'ok: 予約つき', input: { ...base, body: body(ec), attendance: { status: 'recorded', attendanceId: 'a-1', matchedReservation: 'r-1' } } },
    { name: '送信の失敗', input: { ...base, body: body(ec), attendance: { status: 'failed', code: 'AEDILIS_UNREACHABLE' } } },
    { name: 'counter の後退', input: { ...base, body: body(ec, { signCount: 3 }) } },
    { name: '署名の改ざん', input: { ...base, body: body(ec, { signature: (s) => { const o = Buffer.from(s); o[o.length - 1]! ^= 1; return o; } }) } },
    { name: '発行していない challenge', input: { ...base, challenges: ['other'], body: body(ec) } },
    { name: '未登録の credential', input: { ...base, credentials: [seed(ec, { credentialId: 'AAAA' })], body: body(ec) } },
    { name: '本文が JSON でない', input: { ...base, body: '{' } },
    { name: '本文が空', input: { ...base, body: '' } },
    { name: '本文が null', input: { ...base, body: 'null' } },
    { name: '本文が配列', input: { ...base, body: '[]' } },
    { name: 'response が無い', input: { ...base, body: '{}' } },
    { name: 'response が文字列', input: { ...base, body: '{"response":"x"}' } },
    { name: 'id が数', input: { ...base, body: '{"response":{"id":1}}' } },
    { name: '内側の response が無い', input: { ...base, body: '{"response":{"id":"x"}}' } },
    { name: '内側の response が文字列', input: { ...base, body: '{"response":{"id":"x","response":"y"}}' } },
    { name: '署名に詰め物', input: { ...base, body: body(ec, { patchInner: { signature: 'QQ==' } }) } },
    { name: '署名の余りのビットが 0 でない', input: { ...base, body: body(ec, { patchInner: { signature: 'QR' } }) } },
    { name: '署名が空', input: { ...base, body: body(ec, { patchInner: { signature: '' } }) } },
    { name: 'clientDataJSON が無い', input: { ...base, body: body(ec, { patchInner: { clientDataJSON: undefined } }) } },
    { name: 'clientDataJSON が JSON でない', input: { ...base, body: body(ec, { clientText: '{' }) } },
    { name: 'clientDataJSON の先頭に BOM', input: { ...base, body: body(ec, { clientText: `\uFEFF{"challenge":"${CHALLENGE}"}` }) } },
    { name: 'challenge が空', input: { ...base, body: body(ec, { client: { challenge: '' } }) } },
    { name: 'challenge が数', input: { ...base, body: body(ec, { client: { challenge: 1 } }) } },
    { name: 'clientDataJSON に余分な文字 (challenge は読めて検証で落ちる)', input: { ...base, body: body(ec, { patchInner: { clientDataJSON: `!${raw({})}` } }) } },
    { name: 'origin 違いでも challenge は消費する', input: { ...base, body: body(ec, { client: { origin: 'https://evil.example.test' } }) } },
    { name: 'type 違い', input: { ...base, body: body(ec, { patch: { type: 'x' } }) } },
  ];
}

const BEGIN_INPUTS: CredentialSeed[][] = [
  [],
  [{ userId: 'u', credentialId: 'AAAA', publicKey: 'AA==', counter: 0, transports: ['internal', 'hybrid'] }],
  [{ userId: 'u', credentialId: 'AAAA', publicKey: 'AA==', counter: 0, transports: [] }],
  [{ userId: 'u', credentialId: 'AA==', publicKey: 'AA==', counter: 9, transports: ['usb'] }],
];

// --- 組み立て ------------------------------------------------------------------------------------
/** mulberry32。fixture の乱数入力を毎回同じにする。 */
function prng(seed: number): () => number {
  let state = seed >>> 0;
  return () => {
    state = (state + 0x6d2b79f5) >>> 0;
    let t = state;
    t = Math.imul(t ^ (t >>> 15), t | 1);
    t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

type Answer = (input: never) => unknown;
const ANSWERS: Record<string, Answer> = {
  base64: answerBase64 as Answer,
  cbor: answerCbor as Answer,
  authenticatorData: answerAuthenticatorData as Answer,
  assertions: answerAssertion as Answer,
  finish: answerFinish as Answer,
  begin: answerBegin as Answer,
};

type Fixture = Record<string, Array<Case<unknown, unknown>>>;

async function answered(section: string, inputs: Array<Omit<Case<unknown, never>, 'output'>>): Promise<Array<Case<unknown, unknown>>> {
  const out: Array<Case<unknown, unknown>> = [];
  for (const { name, input, stricter } of inputs) {
    // JSON を通した後の値で答えを取る (undefined の項目は落ちる)。C++ 版が見る入力と揃える。
    const plain = JSON.parse(JSON.stringify(input)) as unknown;
    const output = JSON.parse(JSON.stringify(await ANSWERS[section]!(plain as never))) as unknown;
    out.push({ ...(name ? { name } : {}), input: plain, output, ...(stricter ? { stricter } : {}) });
  }
  return out;
}

async function randomSections(seed: number, count: number): Promise<Fixture> {
  const random = prng(seed);
  const wrap = (inputs: unknown[]) => inputs.map((input) => ({ input }));
  return {
    base64: await answered('base64', wrap(base64Texts(random, count))),
    cbor: await answered('cbor', wrap([...FIXED_CBOR, ...Array.from({ length: count }, () => hex(Uint8Array.from(mutate(random, randomCbor(random)))))])),
    authenticatorData: await answered('authenticatorData', wrap(authenticatorDataInputs(random, count))),
  };
}

const lines = (fixture: Fixture) =>
  `{\n${Object.entries(fixture).map(([section, cases]) => `${JSON.stringify(section)}:[\n${cases.map((entry) => JSON.stringify(entry)).join(',\n')}\n]`).join(',\n')}\n}\n`;

const [mode, seed, count] = process.argv.slice(2);
if (mode === 'fixture') {
  const fixture: Fixture = {
    ...await randomSections(20261224, 200),
    assertions: await answered('assertions', assertionInputs()),
    finish: await answered('finish', finishInputs()),
    begin: await answered('begin', BEGIN_INPUTS.map((input) => ({ input }))),
  };
  writeFileSync(FIXTURE, lines(fixture));
  console.log(`wrote ${Object.entries(fixture).map(([section, cases]) => `${section} ${cases.length}`).join(', ')}`);
} else if (mode === 'check') {
  const fixture = JSON.parse(readFileSync(FIXTURE, 'utf8')) as Fixture;
  let total = 0;
  for (const [section, cases] of Object.entries(fixture)) {
    for (const [index, entry] of (await answered(section, cases as never)).entries()) {
      total += 1;
      if (isDeepStrictEqual(entry.output, cases[index]!.output)) continue;
      console.error(`${section}[${index}] ${entry.name ?? ''}\n  fixture: ${JSON.stringify(cases[index]!.output)}\n  node:    ${JSON.stringify(entry.output)}`);
      process.exitCode = 1;
    }
  }
  console.log(`checked ${total} cases`);
} else if (mode === 'random') {
  process.stdout.write(lines(await randomSections(Number(seed), Number(count))));
} else {
  console.error('usage: webauthn-fixtures.ts fixture | check | random <seed> <count>');
  process.exitCode = 2;
}
