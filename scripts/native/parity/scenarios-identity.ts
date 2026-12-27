// 段4 の後半の経路のうち、顔照合・職員・登録・審査と、その裏の Cernere との同期。

import type Database from 'better-sqlite3';
import { recordFaceEvent, upsertCredential, upsertFaceConsentCopy } from '../../../server/db.ts';
import { loadLocalFaceKeys } from '../../../server/face/local-key.ts';
import { storeFacePhoto, storeFaceTemplate } from '../../../server/face/local-store.ts';
import { createSoftAuthenticator } from '../../../test/webauthn-soft-authenticator.ts';
import { type RequestOptions, type Scenario, type Side, type UpstreamHandler, type World } from './harness.ts';
import { aedilisEnv, FACILITY_ID, nonce, recorded, student, world } from './scenarios-checkin.ts';

const MODEL_ID = 'insightface/glintr100@1';
const DAY_MS = 86_400_000;
const CONSENT_POLICY = 'GET /api/identity/face-consent/policy';
const consentPolicy: UpstreamHandler = () => ({ body: { version: 'face-policy-7', text: 'Cernere が配る同意文' } });
const staff = createSoftAuthenticator({ userHandle: 'staff-1' });

/** 番号ごとに違う向きの特徴量。noise を足すと少しだけずれる。 */
export function face(index: number, noise = 0): Float32Array {
  const out = new Float32Array(512);
  for (let i = 0; i < 512; i += 1) out[i] = Math.sin((i + 1) * (index * 7 + 3)) + noise * Math.cos((i + 1) * 11);
  return out;
}
export const encoded = (embedding: Float32Array): string => Buffer.from(embedding.buffer).toString('base64');
const JPEG = Buffer.from([0xff, 0xd8, 0xff, 0xe0, 0, 1, 2, 3, 0x0d, 0x0a, 0x2d, 0x2d, 0xff, 0xd9]);

type Part = { name: string; value: string | Buffer; filename?: string; type?: string };
export function multipart(parts: readonly Part[], boundary = 'parity-boundary-0123456789abcdef'): RequestOptions {
  const chunks: Buffer[] = [];
  for (const part of parts) {
    const filename = part.filename === undefined ? '' : `; filename="${part.filename}"`;
    const type = part.type === undefined ? '' : `Content-Type: ${part.type}\r\n`;
    chunks.push(Buffer.from(`--${boundary}\r\nContent-Disposition: form-data; name="${part.name}"${filename}\r\n${type}\r\n`), Buffer.from(part.value), Buffer.from('\r\n'));
  }
  chunks.push(Buffer.from(`--${boundary}--\r\n`));
  return { method: 'POST', body: Buffer.concat(chunks), headers: { 'content-type': `multipart/form-data; boundary=${boundary}` } };
}
export const image = (name: string, value: Buffer = JPEG, type = 'image/jpeg'): Part => ({ name, value, filename: 'frame.jpg', type });

interface Seen { quality?: unknown; liveness?: unknown; embedding?: unknown; blendshapes?: unknown; pose?: unknown }
const good = { pass: true, fail: [] };
export const analyzed = (...faces: unknown[]): UpstreamHandler => () => ({ body: { faces } });
export const seen = (index: number, more: Seen = {}): Seen => ({ quality: good, liveness: 0.99, embedding: encoded(face(index, 0.05)), ...more });

export function withFaces(base: World): World {
  return {
    ...base,
    seed: (db: Database.Database, dataDir: string) => {
      base.seed(db, dataDir);
      upsertCredential(db, { userId: 'staff-1', credentialId: staff.credentialId, publicKey: staff.publicKeyCoseBase64, counter: 0, transports: ['internal'], roles: ['staff'] });
      const keys = loadLocalFaceKeys(dataDir);
      const now = Date.now();
      const store = (userId: string, index: number, more: Partial<Parameters<typeof storeFaceTemplate>[2]> = {}) => storeFaceTemplate(db, keys, {
        userId, facilityId: FACILITY_ID, template: face(index), modelId: MODEL_ID, quality: 1, state: 'active', consentId: `consent-${userId}`, enrolledBy: 'staff-1', ...more,
      });
      store('student-1', 1);
      store('student-2', 2);
      store('twin-a', 5);
      store('twin-b', 5);
      store('other-model', 3, { modelId: 'old-model' });
      store('expired-1', 4, { enrolledAt: now - 366 * DAY_MS });
      store('pending-1', 6, { state: 'pending', consentId: null, enrolledBy: null });
      store('pending-2', 7, { state: 'pending' });
      for (const userId of ['pending-1', 'student-1']) storeFacePhoto(db, keys, { userId, facilityId: FACILITY_ID, bytes: JPEG, contentType: 'image/jpeg', consentId: null });
      upsertFaceConsentCopy(db, { userId: 'student-2', consentId: 'consent-student-2', policyVersion: 'face-local-v2', at: now, revokedAt: null });
    },
  };
}

export async function newSession(side: Side): Promise<string> {
  const answer = await side.send('/kiosk/identity/session', { json: { purpose: 'verify' }, headers: { 'x-ostiarius-nonce': await nonce(side) } });
  return answer.json.sessionId as string;
}

export async function staffLogin(side: Side): Promise<string> {
  const begin = await side.send('/identity/staff/begin', { method: 'POST' });
  const finish = await side.send('/identity/staff/finish', { json: { response: staff.buildAssertion(begin.json.challenge, `http://localhost:${side.port}`, 'localhost') } });
  return finish.json.staffSession as string;
}

export const EVENTS = 'SELECT kind, method, outcome, subject_user, actor_user, session_id, reason FROM verification_events ORDER BY id';
export const OUTBOX = 'SELECT target, payload, attempts, next_at FROM outbox ORDER BY id';
export const TEMPLATES = 'SELECT user_id, facility_id, length(template_enc) AS size, model_id, quality, version, state, consent_id, enrolled_by, enrolled_at FROM face_templates ORDER BY user_id';
export const PHOTOS = 'SELECT user_id, facility_id, length(photo_enc) AS size, content_type, consent_id, created_at FROM face_photos ORDER BY user_id';
export const CONSENTS = 'SELECT * FROM face_consents_copy ORDER BY user_id';

/** 指示された動作をした顔。 */
function moved(kind: string): Seen {
  const pose = { turn_left: { yaw: -20, pitch: 0 }, turn_right: { yaw: 20, pitch: 0 }, nod: { yaw: 0, pitch: -15 } }[kind] ?? { yaw: 0, pitch: 0 };
  const eyes = kind === 'blink' ? 0.9 : 0;
  return { pose, blendshapes: { eyeBlinkLeft: eyes, eyeBlinkRight: eyes } };
}

async function faceFrames(side: Side): Promise<void> {
  side.upstream.on('POST /api/checkin/gateway-verify', recorded);
  const frame = (label: string, id: string, path = '/kiosk/identity/face/frame') =>
    side.request(label, path, multipart([{ name: 'sessionId', value: id }, image('frame')]));
  const id = await newSession(side);
  await side.request('本文なし', '/identity/face/frame', { method: 'POST' });
  await side.request('JSON の本文', '/identity/face/frame', { json: { sessionId: id } });
  await side.request('urlencoded の本文', '/identity/face/frame', { method: 'POST', body: `sessionId=${id}&frame=x`, headers: { 'content-type': 'application/x-www-form-urlencoded' } });
  await side.request('frame なし', '/identity/face/frame', multipart([{ name: 'sessionId', value: id }]));
  await side.request('frame がファイルでない', '/identity/face/frame', multipart([{ name: 'sessionId', value: id }, { name: 'frame', value: 'x' }]));
  await side.request('sessionId がファイル', '/identity/face/frame', multipart([image('sessionId'), image('frame')]));
  await side.request('大きすぎる frame', '/identity/face/frame', multipart([{ name: 'sessionId', value: id }, image('frame', Buffer.alloc(200_001))]));
  await side.request('壊れた multipart', '/identity/face/frame', { method: 'POST', body: '--x\r\nbroken', headers: { 'content-type': 'multipart/form-data; boundary=x' } });
  await side.request('boundary なし', '/identity/face/frame', { method: 'POST', body: 'x', headers: { 'content-type': 'multipart/form-data' } });
  await side.request('後勝ちの sessionId', '/identity/face/frame', multipart([{ name: 'sessionId', value: id }, image('frame'), { name: 'sessionId', value: 'none' }]));
  await frame('知らないセッション', 'none', '/identity/face/frame');
  await frame('sidecar が 404', id);
  side.upstream.on('POST /v1/analyze', () => 'drop');
  await frame('sidecar が切断', id);
  const answers: Array<[string, UpstreamHandler]> = [
    ['JSON でない', () => ({ raw: 'x' })], ['null', () => ({ raw: 'null' })], ['faces なし', () => ({ body: {} })], ['顔なし', analyzed()], ['null の顔', analyzed(null)],
    ['quality なし', analyzed({})], ['品質不足', analyzed({ quality: { pass: false, fail: ['too_dark', 'blurry'] } })],
    ['品質不足 (理由なし)', analyzed({ quality: { pass: false, fail: [] } })], ['生体性が低い', analyzed(seen(1, { liveness: 0.1 }))],
    ['生体性なし', analyzed(seen(1, { liveness: undefined }))], ['特徴量なし', analyzed(seen(1, { embedding: undefined }))],
    ['短い特徴量', analyzed(seen(1, { embedding: 'AAAA' }))], ['知らない顔', analyzed(seen(9))], ['別モデルの人', analyzed(seen(3))],
    ['同意が切れた人', analyzed(seen(4))], ['審査待ちの人', analyzed(seen(6))], ['似た 2 人', analyzed(seen(5))], ['長さ 0 の特徴量', analyzed(seen(1, { embedding: encoded(new Float32Array(512)) }))],
  ];
  for (const [label, handler] of answers) {
    side.upstream.on('POST /v1/analyze', handler);
    await frame(label, id);
  }
  await side.request('session の状態', `/kiosk/identity/session/${id}`);

  // 3 回続けて一致 → 動作の指示 → 確定
  const matched = await newSession(side);
  side.upstream.on('POST /v1/analyze', analyzed(seen(1)));
  await frame('一致 1', matched);
  await frame('一致 2', matched);
  side.upstream.on('POST /v1/analyze', analyzed(seen(2)));
  await frame('別の人で数え直し', matched);
  side.upstream.on('POST /v1/analyze', analyzed(seen(1)));
  await frame('一致 1 (2 回目)', matched);
  await frame('一致 2 (2 回目)', matched);
  const prompt = await frame('一致 3', matched);
  const kind = prompt.json.challenge.kind as string;
  await frame('動いていない', matched);
  side.upstream.on('POST /v1/analyze', analyzed(seen(1, moved(kind))));
  await frame('動いた', matched);
  side.upstream.on('POST /v1/analyze', analyzed(seen(1)));
  await frame('戻って確定', matched);
  await frame('確定の後', matched);
  await side.request('確定した session', `/kiosk/identity/session/${matched}`);

  // 指示の途中で別の人に替わる
  const swapped = await newSession(side);
  for (let i = 0; i < 3; i += 1) await side.send('/identity/face/frame', multipart([{ name: 'sessionId', value: swapped }, image('frame')]));
  side.upstream.on('POST /v1/analyze', analyzed(seen(2)));
  await frame('指示の途中で別の人', swapped);
  await frame('終わった session', swapped);

  // 似た 2 人が続くと諦める
  const twins = await newSession(side);
  side.upstream.on('POST /v1/analyze', analyzed(seen(5)));
  for (let i = 0; i < 10; i += 1) await frame(`似た 2 人 ${i}`, twins);
  const spoofed = await newSession(side);
  side.upstream.on('POST /v1/analyze', analyzed(seen(1, { liveness: 0 })));
  for (let i = 0; i < 3; i += 1) await frame(`写真の提示 ${i}`, spoofed);
  side.recordRows('監査イベント', EVENTS);
  side.recordRows('outbox', OUTBOX);
}

/** 動作の指示なしの設定と、Aedilis に届かないときの再送待ち。 */
async function passiveFace(side: Side): Promise<void> {
  side.upstream.on('POST /api/checkin/gateway-verify', () => ({ status: 503, body: {} }));
  side.upstream.on('POST /v1/analyze', analyzed(seen(2)));
  const id = await newSession(side);
  for (let i = 0; i < 3; i += 1) await side.request(`一致 ${i + 1}`, '/kiosk/identity/face/frame', multipart([{ name: 'sessionId', value: id }, image('frame')]));
  side.recordRows('監査イベント', EVENTS);
  side.recordRows('outbox', OUTBOX);
}

async function staffTools(side: Side): Promise<void> {
  side.upstream.on('POST /api/checkin/gateway-verify', recorded);
  const origin = `http://localhost:${side.port}`;
  const begin = await side.request('begin', '/identity/staff/begin', { method: 'POST' });
  await side.request('finish: 本文なし', '/identity/staff/finish', { method: 'POST' });
  await side.request('finish: 生徒', '/identity/staff/finish', { json: { response: student.buildAssertion(begin.json.challenge, origin, 'localhost') } });
  const next = await side.send('/identity/staff/begin', { method: 'POST' });
  const login = await side.request('finish: 職員', '/identity/staff/finish', { json: { response: staff.buildAssertion(next.json.challenge, origin, 'localhost') } });
  const actor = { 'x-ostiarius-staff': login.json.staffSession as string };
  for (const headers of [{}, { 'x-ostiarius-staff': '' }, { 'x-ostiarius-staff': 'wrong' }] as Array<Record<string, string>>) {
    await side.request(`権限なし ${JSON.stringify(headers)}`, '/identity/staff/roster', { headers });
    await side.request(`権限なしの写真 ${JSON.stringify(headers)}`, '/identity/face-photo/student-1', { headers });
    await side.request(`権限なしの sync ${JSON.stringify(headers)}`, '/identity/admin/sync', { method: 'POST', headers });
    await side.request(`権限なしの override ${JSON.stringify(headers)}`, '/identity/staff/override', { json: { subjectUserId: 'student-1', reasonCode: 'other' }, headers: { ...headers, 'x-ostiarius-nonce': await nonce(side) } });
  }
  for (const query of ['', '?q=student', '?q=+student-1%20', '?q=%E3%81%82', '?q=%zz', '?q=', '?x=1&q=twin&q=student']) await side.request(`名簿 ${query}`, `/identity/staff/roster${query}`, { headers: actor });
  await side.request('写真', '/identity/face-photo/student-1', { headers: actor });
  await side.request('写真なし', '/identity/face-photo/student-2', { headers: actor });
  await side.request('写真: 復号したパス', '/identity/face-photo/student%2D1', { headers: actor });
  await side.request('写真: HEAD', '/identity/face-photo/student-1', { method: 'HEAD', headers: actor });
  const override = async (label: string, json: unknown) => side.request(label, '/identity/staff/override', { json, headers: { ...actor, 'x-ostiarius-nonce': await nonce(side) } });
  for (const json of [null, {}, { subjectUserId: 'student-1' }, { subjectUserId: 'student-1', reasonCode: 'because' }, { subjectUserId: 1, reasonCode: 'other' }]) await override(`override: ${JSON.stringify(json)}`, json);
  await override('override', { subjectUserId: 'student-1', reasonCode: 'camera_down' });
  side.upstream.on('POST /api/checkin/gateway-verify', () => 'drop');
  await override('override: Aedilis に届かない', { subjectUserId: 'student-2', reasonCode: 'no_device' });
  await override('override: 1 日の上限', { subjectUserId: 'student-2', reasonCode: 'no_device' });
  side.recordRows('監査イベント', EVENTS);
  side.recordRows('outbox', OUTBOX);
}

async function enroll(side: Side): Promise<void> {
  const actor = { 'x-ostiarius-staff': await staffLogin(side) };
  const other = { 'x-ostiarius-staff': await staffLogin(side) };
  const post = (label: string, path: string, json: unknown, headers: Record<string, string> = actor) => side.request(label, `/identity/enroll/${path}`, { json, headers });
  const exchanged: UpstreamHandler = () => ({ body: { userId: 'student-7', accessToken: 'student-token', expiresIn: 900 } });
  await post('start: 権限なし', 'start', { studentAuthCode: 'code' }, {});
  // 同意の版と文面が取れない間は始めない。
  const policies: Array<[string, UpstreamHandler]> = [
    ['なし', () => ({ status: 503, body: {} })], ['文面なし', () => ({ body: { version: 'face-policy-7' } })], ['null', () => ({ raw: 'null' })], ['切断', () => 'drop'], ['あり', consentPolicy],
  ];
  for (const [label, handler] of policies) {
    side.upstream.on(CONSENT_POLICY, handler);
    await post(`start: 同意文 ${label}`, 'start', { studentAuthCode: '' });
  }
  const answers: Array<[string, UpstreamHandler]> = [
    ['拒否', () => ({ status: 401, body: { error: 'x' } })], ['JSON でない', () => ({ raw: 'x' })], ['期限が違う', () => ({ body: { userId: 'u', accessToken: 't', expiresIn: 3600 } })],
    ['期限なし', () => ({ body: { userId: 'u', accessToken: 't' } })], ['切断', () => 'drop'], ['成功', exchanged],
  ];
  let id = '';
  for (const [label, handler] of answers) {
    side.upstream.on('POST /api/auth/code/exchange', handler);
    id = (await post(`start: ${label}`, 'start', { studentAuthCode: 'code-1' })).json.enrollId as string;
  }
  for (const code of ['', 1, null]) await post(`start: code ${JSON.stringify(code)}`, 'start', { studentAuthCode: code });
  const shot = (label: string, enrollId = id, headers: Record<string, string> = actor) => {
    const body = multipart([{ name: 'enrollId', value: enrollId }, image('frame')]);
    return side.request(label, '/identity/enroll/frame', { ...body, headers: { ...body.headers, ...headers } });
  };
  const photo = (label: string, part: Part = image('photo'), headers: Record<string, string> = actor, enrollId = id) => {
    const body = multipart([{ name: 'enrollId', value: enrollId }, part]);
    return side.request(label, '/identity/enroll/photo', { ...body, headers: { ...body.headers, ...headers } });
  };
  side.upstream.on('POST /v1/embed-batch', () => ({ body: { embeddings: [encoded(face(7))], qualities: [{ pass: true }] } }));
  await shot('同意の前の撮影');
  await photo('同意の前の写真');
  await post('同意の前の commit', 'commit', { enrollId: id });
  for (const json of [null, { enrollId: id }, { enrollId: id, accepted: 'true' }, { accepted: true }]) await post(`consent: ${JSON.stringify(json)?.replace(id, '<id>')}`, 'consent', json);
  await post('consent: 権限なし', 'consent', { enrollId: id, accepted: true }, {});
  await post('consent: 知らない登録', 'consent', { enrollId: 'none', accepted: true });
  const consents: Array<[string, UpstreamHandler]> = [
    ['500', () => ({ status: 500, body: {} })], ['知らない版', () => ({ status: 422, body: {} })], ['形が違う', () => ({ body: { at: 1 } })], ['切断', () => 'drop'],
    ['記録', ({ body }) => (body.includes('face-policy-7') ? { body: { consentId: 'consent-7', at: '2023-11-14T22:13:20.000Z' } } : { status: 400, body: {} })],
  ];
  for (const [label, handler] of consents) {
    side.upstream.on('POST /api/identity/face-consent', handler);
    await post(`consent: ${label}`, 'consent', { enrollId: id, accepted: true });
  }
  await post('consent: 2 回目 (token は捨てた)', 'consent', { enrollId: id, accepted: true });
  await shot('撮影: 権限なし', id, {});
  await shot('撮影: 別の職員セッション', id, other);
  await shot('撮影: 知らない登録', 'none');
  await side.request('撮影: 本文なし', '/identity/enroll/frame', { method: 'POST', headers: actor });
  for (const [label, handler] of [
    ['顔なし', () => ({ body: { embeddings: [null], qualities: [{ pass: false }] } })], ['空', () => ({ body: { embeddings: [], qualities: [] } })],
    ['形が違う', () => ({ body: {} })], ['500', () => ({ status: 500, body: {} })],
  ] as Array<[string, UpstreamHandler]>) {
    side.upstream.on('POST /v1/embed-batch', handler);
    await shot(`撮影: ${label}`);
  }
  await photo('写真: sidecar が 500');
  side.upstream.on('POST /v1/embed-batch', () => ({ body: { embeddings: [null], qualities: [{ pass: false }] } }));
  await photo('写真: 顔なし');
  await photo('写真: 種類が違う', image('photo', JPEG, 'image/gif'));
  await photo('写真: 種類の大文字', image('photo', JPEG, 'IMAGE/PNG'));
  await photo('写真: 種類なし', { name: 'photo', value: JPEG, filename: 'x.jpg' });
  await photo('写真: 大きすぎる', image('photo', Buffer.alloc(2_000_001)));
  await photo('写真: 権限なし', image('photo'), {});
  await photo('写真: 知らない登録', image('photo'), actor, 'none');
  await photo('写真: 中継ヘッダ', image('photo'), { ...actor, 'x-forwarded-for': '10.0.0.1' });
  side.upstream.on('POST /v1/embed-batch', () => ({ body: { embeddings: [encoded(face(7))], qualities: [{ pass: true }] } }));
  await photo('写真');
  side.recordRows('写真の後のテンプレート', TEMPLATES);
  for (let i = 0; i < 5; i += 1) {
    side.upstream.on('POST /v1/embed-batch', () => ({ body: { embeddings: [encoded(face(7, i / 10))], qualities: [{ pass: i !== 0 }] } }));
    await shot(`撮影 ${i + 1}`);
  }
  await post('commit: 足りない', 'commit', { enrollId: id });
  await shot('撮影 6');
  await post('commit: 権限なし', 'commit', { enrollId: id }, {});
  await post('commit: enrollId なし', 'commit', {});
  await post('commit', 'commit', { enrollId: id });
  await post('commit: 2 回目', 'commit', { enrollId: id });

  side.upstream.on('POST /api/auth/code/exchange', exchanged);
  const second = (await side.send('/identity/enroll/start', { json: { studentAuthCode: 'code' }, headers: actor })).json.enrollId as string;
  const remove = (label: string, path: string, headers: Record<string, string> = actor) => side.request(label, `/identity/enroll/${path}`, { method: 'DELETE', headers });
  await remove('取りやめ: 権限なし', second, {});
  await remove('取りやめ', second);
  await remove('取りやめ: 2 回目', second);
  // 示した版が今の版でなくなっていたら、始めからやり直してもらう。
  const outdated = (await side.send('/identity/enroll/start', { json: { studentAuthCode: 'code' }, headers: actor })).json.enrollId as string;
  side.upstream.on('POST /api/identity/face-consent', () => ({ status: 409, body: { error: 'current_policy_consent_required' } }));
  await post('consent: 版が変わった', 'consent', { enrollId: outdated, accepted: true });
  await post('consent: 版が変わった後', 'consent', { enrollId: outdated, accepted: true });
  await remove('登録の削除: 権限なし', 'registration/student-1', {});
  await remove('登録の削除: 中継ヘッダ', 'registration/student-1', { ...actor, 'x-forwarded-for': '10.0.0.1' });
  await remove('登録の削除', 'registration/student-1');
  await remove('登録の削除: 2 回目', 'registration/student-1');
  // 撮った特徴量の平均が、照合に使える形で保存されていること。
  side.upstream.on('POST /v1/analyze', analyzed(seen(7, { liveness: 0.99 })));
  const session = await newSession(side);
  await side.request('登録した人の照合', '/kiosk/identity/face/frame', multipart([{ name: 'sessionId', value: session }, image('frame')]));
  for (const [label, sql] of [['監査イベント', EVENTS], ['outbox', OUTBOX], ['テンプレート', TEMPLATES], ['写真', PHOTOS], ['同意の写し', CONSENTS]] as const) side.recordRows(label, sql);
}

async function review(side: Side): Promise<void> {
  const actor = { 'x-ostiarius-staff': await staffLogin(side) };
  const post = (label: string, path: string, json: unknown, headers: Record<string, string> = actor) => side.request(label, `/identity/review/${path}`, { json, headers });
  await side.request('候補: 権限なし', '/identity/review/candidates');
  const rosters: Array<[string, UpstreamHandler]> = [
    ['名簿なし', () => ({ status: 503, body: {} })], ['名簿が null', () => ({ raw: 'null' })], ['名簿の形が違う', () => ({ body: { users: 1 } })], ['切断', () => 'drop'],
    ['名簿', () => ({ body: { users: [{ userId: 'student-1' }, { userId: 'new-1', hint: '山田' }, { userId: 'new-2', hint: '', roles: ['student'] }, { userId: 'staff-9', roles: ['student', 'staff'] },
      { userId: '' }, null, 1, { userId: 5 }, { userId: 'あい😀', roles: 'staff' }] } })],
  ];
  for (const [label, handler] of rosters) {
    side.upstream.on('GET /api/identity/roster', handler);
    await side.request(`候補: ${label}`, '/identity/review/candidates', { headers: actor });
  }
  await post('承認: 権限なし', 'approve', { userId: 'pending-1' }, {});
  await post('承認: 中継ヘッダ', 'approve', { userId: 'pending-1' }, { ...actor, forwarded: 'for=1' });
  for (const json of [null, {}, { userId: '' }, { userId: 'pending-1', mode: 'x' }, { userId: 'pending-1' }, { userId: 'pending-1', mode: 1, enrollId: 'none' }, { userId: 'nobody', mode: 'promote-photo' }, { userId: 'pending-1', mode: 'promote-photo' }]) await post(`承認: ${JSON.stringify(json)}`, 'approve', json);
  for (const json of [null, {}, { userId: 'pending-2' }, { userId: 'pending-2', reason: '  ' }, { userId: 'pending-2', reason: '😀'.repeat(129) }, { userId: 'nobody', reason: 'x' }, { userId: 'pending-2', reason: ' 別人の写真 ' }]) await post(`却下: ${JSON.stringify(json)?.slice(0, 60)}`, 'reject', json);

  // 撮り直しての承認
  side.upstream.on('POST /api/auth/code/exchange', () => ({ body: { userId: 'new-1', accessToken: 'student-token', expiresIn: 900 } }));
  side.upstream.on('POST /api/identity/face-consent', () => ({ body: { consentId: 'consent-new-1' } }));
  side.upstream.on('POST /v1/embed-batch', () => ({ body: { embeddings: [encoded(face(8))], qualities: [{ pass: true }] } }));
  await post('撮り直し: 権限なし', 'reenroll/start', { userId: 'new-1', studentAuthCode: 'code' }, {});
  await post('撮り直し: userId なし', 'reenroll/start', { studentAuthCode: 'code' });
  await post('撮り直し: code なし', 'reenroll/start', { userId: 'new-1' });
  await post('撮り直し: 同意文なし', 'reenroll/start', { userId: 'new-1', studentAuthCode: 'code' });
  side.upstream.on(CONSENT_POLICY, consentPolicy);
  await post('撮り直し: 別の生徒', 'reenroll/start', { userId: 'new-2', studentAuthCode: 'code' });
  const enrollId = (await post('撮り直し', 'reenroll/start', { userId: 'new-1', studentAuthCode: 'code' })).json.enrollId as string;
  await post('撮り直しの承認: 同意の前', 'approve', { userId: 'new-1', enrollId });
  await side.request('撮り直しの同意', '/identity/enroll/consent', { json: { enrollId, accepted: true }, headers: actor });
  await post('撮り直しの承認: 撮影の前', 'approve', { userId: 'new-1', enrollId });
  const body = multipart([{ name: 'enrollId', value: enrollId }, image('frame')]);
  for (let i = 0; i < 6; i += 1) await side.send('/identity/enroll/frame', { ...body, headers: { ...body.headers, ...actor } });
  await post('撮り直しの承認: 別の生徒', 'approve', { userId: 'new-2', enrollId });
  await post('撮り直しの承認', 'approve', { userId: 'new-1', enrollId, mode: 'reenroll' });
  for (const [label, sql] of [['監査イベント', EVENTS], ['テンプレート', TEMPLATES], ['写真', PHOTOS], ['同意の写し', CONSENTS]] as const) side.recordRows(label, sql);
}

/** Cernere を使わない設定。 */
async function localConsent(side: Side): Promise<void> {
  // 同期は要求と並んで走るので、届くのを待つ。ほかの同期が来ないことは最後に見る。
  await side.recordBackground('起動時の passkey', '/api/auth/passkey/export', 1);
  const actor = { 'x-ostiarius-staff': await staffLogin(side) };
  for (const code of ['student-7', 'local:', 'local:student-7']) await side.request(`start: ${code}`, '/identity/enroll/start', { json: { studentAuthCode: code }, headers: actor });
  const { enrollId } = (await side.send('/identity/enroll/start', { json: { studentAuthCode: 'local:student-7' }, headers: actor })).json as { enrollId: string };
  await side.request('consent', '/identity/enroll/consent', { json: { enrollId, accepted: true }, headers: actor });
  side.recordRows('同意の写し', CONSENTS);
  side.transcript.push({ label: '起動時の同期', paths: [...new Set(side.upstream.background.map((received) => received.path.split('?')[0]))].filter((path) => path !== '/v1/health') });
}

/** Cernere からの同期: passkey・失効指示・同意。 */
async function cernereSync(side: Side): Promise<void> {
  // 起動時の 1 回は偽の Cernere の答えがまだ無い (404)。
  await side.recordBackground('起動時の passkey', '/api/auth/passkey/export', 1);
  await side.recordBackground('起動時の失効指示', '/api/identity/face-revocations', 1);
  await side.recordBackground('起動時の同意', '/api/identity/face-consents', 1);
  const actor = { 'x-ostiarius-staff': await staffLogin(side) };
  const sync = async (label: string, revocations: UpstreamHandler, consents: UpstreamHandler): Promise<void> => {
    side.upstream.on('GET /api/identity/face-revocations', revocations);
    side.upstream.on('GET /api/identity/face-consents', consents);
    await side.request(label, '/identity/admin/sync', { method: 'POST', headers: actor });
  };
  const missing: UpstreamHandler = () => ({ status: 404, body: {} });
  await sync('API が無い', missing, missing);
  await sync('500 と切断', () => ({ status: 500, body: {} }), () => 'drop');
  await sync('JSON でない・null', () => ({ raw: 'x' }), () => ({ raw: 'null' }));
  await sync('形が違う', () => ({ body: [] }), () => ({ body: { consents: 'x' } }));
  side.recordRows('同期の位置', 'SELECT key, CAST(value AS INTEGER) AS value FROM sync_state');
  const now = Date.now();
  const iso = (ms: number): string => new Date(ms).toISOString();
  await sync('適用', () => ({ body: { revocations: [{ userId: 'student-1', reason: 'withdrawn', at: iso(now) }, { userId: 'nobody' }, { userId: '' }, null, { userId: 'pending-1' }] } }),
    () => ({ body: { consents: [
      { userId: 'student-2', consentId: 'c2', policyVersion: 'face-local-v2', at: iso(now - 1000), revokedAt: null }, { userId: 'twin-a', consentId: 'ca', at: now - 366 * DAY_MS },
      { userId: 'twin-b', consentId: 'cb', revokedAt: iso(now) }, { userId: 'x' }, 5,
      { userId: 'student-2', consentId: 'c2-old', at: iso(now - 2 * DAY_MS), revokedAt: iso(now - 1000) },
    ] } }));
  await side.recordBackground('6 回目の失効指示の位置', '/api/identity/face-revocations', 6);
  side.recordRows('テンプレート', TEMPLATES);
  side.recordRows('写真', PHOTOS);
  side.recordRows('同意の写し', CONSENTS);
  await side.request('health', '/api/health');
}

const manyOverrides = (base: World): World => ({
  ...base,
  seed: (db, dataDir) => {
    base.seed(db, dataDir);
    for (let i = 0; i < 18; i += 1) recordFaceEvent(db, { kind: 'staff_override', outcome: 'issued', subjectUser: 'x', actorUser: 'staff-1' });
  },
});

export const identityScenarios = (): Scenario[] => [
  { name: '顔照合', world: withFaces(world(aedilisEnv)), run: faceFrames },
  { name: '顔照合 (動作の指示なし)', world: withFaces(world({ ...aedilisEnv, OSTIARIUS_FACE_CHALLENGE: 'off' })), run: passiveFace },
  { name: '職員', world: manyOverrides(withFaces(world(aedilisEnv))), run: staffTools },
  { name: '顔の登録', world: withFaces(world(aedilisEnv)), run: enroll },
  { name: '写真の審査', world: withFaces(world(aedilisEnv)), run: review },
  { name: '顔の登録 (Cernere なし)', world: withFaces(world({ OSTIARIUS_FACE_CONSENT_SOURCE: 'local' })), run: localConsent },
  { name: 'Cernere との同期', world: withFaces(world({})), run: cernereSync },
];
