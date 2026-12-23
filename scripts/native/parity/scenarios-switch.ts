// 段7 の通し稽古: 同じデータ置き場のまま Node 版 → C++ 版 → Node 版と入れ替え、ずっと Node 版だった場合と同じ結果に
// なること (切り替えと戻し)。前のサーバーが書いた鍵・passkey・顔データ・未送信の出席を、次のサーバーが引き継ぐ。

import { writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { type Answer, type Scenario, type Side, type World } from './harness.ts';
import { aedilisEnv, recorded, student, world } from './scenarios-checkin.ts';
import { analyzed, CONSENTS, encoded, EVENTS, face, image, multipart, newSession, OUTBOX, PHOTOS, seen, staffLogin, TEMPLATES, withFaces } from './scenarios-identity.ts';

const VERIFY = 'POST /api/checkin/gateway-verify';
/** 未送信の出席は 30 秒ごとに送り直す。 */
const DELIVERY_WAIT_MS = 75_000;
const SHOTS = 6;

/** 鍵を環境変数でなくデータ置き場のファイル (gateway.key) から読ませる。 */
const withKeyFile = (base: World): World => ({
  ...base,
  env: { ...base.env, OSTIARIUS_PRIVATE_KEY: '' },
  seed: (db, dataDir) => {
    base.seed(db, dataDir);
    writeFileSync(join(dataDir, 'gateway.key'), base.privateKeyPem, { mode: 0o600 });
  },
});

function expectOk(what: string, answer: Answer): Answer {
  if (answer.status !== 200) throw new Error(`${what} が通らない: ${answer.status} ${answer.bytes.toString('utf8')}`);
  return answer;
}

async function passkeyCheckin(side: Side, label: string): Promise<void> {
  side.upstream.on(VERIFY, recorded);
  const begin = await side.send('/checkin/begin', { method: 'POST' });
  const response = student.buildAssertion(begin.json.challenge, `http://localhost:${side.port}`, 'localhost');
  expectOk(label, await side.request(label, '/checkin/finish', { json: { response } }));
}

async function faceCheckin(side: Side, label: string, index: number): Promise<void> {
  // Aedilis に届かない間に入れ替えても、出席が未送信のまま次のサーバーへ残ること。
  side.upstream.on(VERIFY, () => 'drop');
  side.upstream.on('POST /v1/analyze', analyzed(seen(index)));
  const session = await newSession(side);
  let last: Answer | undefined;
  for (let i = 0; i < 3; i += 1) last = await side.request(`${label} ${i + 1}`, '/kiosk/identity/face/frame', multipart([{ name: 'sessionId', value: session }, image('frame')]));
  expectOk(label, last!);
  const state = await side.request(`${label}: 結果`, `/kiosk/identity/session/${session}`);
  if (state.json?.state !== 'issued' && state.json?.status !== 'issued') throw new Error(`${label}: 本人と判定されない ${state.bytes.toString('utf8')}`);
}

async function enroll(side: Side, userId: string, index: number): Promise<void> {
  const headers = { 'x-ostiarius-staff': await staffLogin(side) };
  side.upstream.on('POST /v1/embed-batch', () => ({ body: { embeddings: [encoded(face(index))], qualities: [{ pass: true }] } }));
  const { enrollId } = expectOk(`${userId} の登録の開始`, await side.send('/identity/enroll/start', { json: { studentAuthCode: `local:${userId}` }, headers })).json as { enrollId: string };
  expectOk(`${userId} の同意`, await side.send('/identity/enroll/consent', { json: { enrollId, accepted: true }, headers }));
  const shot = multipart([{ name: 'enrollId', value: enrollId }, image('frame')]);
  for (let i = 0; i < SHOTS; i += 1) await side.send('/identity/enroll/frame', { ...shot, headers: { ...shot.headers, ...headers } });
  expectOk(`${userId} の登録`, await side.request(`${userId} の登録`, '/identity/enroll/commit', { json: { enrollId }, headers }));
}

function recordData(side: Side, label: string): void {
  for (const [name, sql] of [
    ['passkey', 'SELECT user_id, credential_id, public_key, counter > 0 AS is_advanced, transports, roles FROM credentials ORDER BY user_id'],
    ['監査イベント', EVENTS], ['未送信', OUTBOX.replace(', attempts, next_at', '')], ['テンプレート', TEMPLATES], ['写真', PHOTOS], ['同意の写し', CONSENTS],
  ] as const) side.recordRows(`${label}: ${name}`, sql);
}

async function rehearsal(side: Side): Promise<void> {
  const generations = [['前の Node 版', 'before-1', 11], ['切り替えた後', 'after-1', 12], ['戻した後', 'back-1', 13]] as const;
  for (const [position, [label, userId, index]] of generations.entries()) {
    if (position > 0) {
      await side.switchServer();
      recordData(side, `${label} (起動の直後)`);
    }
    await side.request(`${label}: 公開鍵`, '/gateway-public-key');
    await side.request(`${label}: health`, '/api/health');
    await passkeyCheckin(side, `${label}: passkey`);
    await enroll(side, userId, index);
    // 自分が登録した人と、これまでのサーバーが登録した人の全員。
    for (const [, known, knownIndex] of generations.slice(0, position + 1)) await faceCheckin(side, `${label}: ${known} の顔`, knownIndex);
    recordData(side, label);
  }
  side.upstream.on(VERIFY, recorded);
  const delivered = () => side.count("SELECT count(*) AS n FROM outbox WHERE target = 'aedilis:attest'") === 0;
  await side.until('未送信の出席の送信', delivered, DELIVERY_WAIT_MS);
}

export const switchScenarios = (): Scenario[] => [
  { name: '切り替えと戻し', isSwitch: true, run: rehearsal,
    world: withKeyFile(withFaces(world({ ...aedilisEnv, OSTIARIUS_FACE_CONSENT_SOURCE: 'local', OSTIARIUS_FACE_CHALLENGE: 'off' }))) },
];
