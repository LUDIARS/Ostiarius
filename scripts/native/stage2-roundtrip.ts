// 段2 の往復確認 (Node ⇄ C++)。同じシナリオを両方で書き、同じ正規形 JSON に落として比べる。
//
//   npx tsx scripts/native/stage2-roundtrip.ts write <dir>   シナリオを <dir> へ書く (DB・鍵・バックアップ)
//   npx tsx scripts/native/stage2-roundtrip.ts dump <dir>    <dir> を読み、正規形 JSON を標準出力へ
//   npx tsx scripts/native/stage2-roundtrip.ts fixture       native/tests/fixtures/stage2/ を作り直す
//
// fixture は Node が書いた DB (C++ が読む側の正解) と、その dump (expected-dump.json)。
// C++ 側 (native/tests/stage2_test.cpp) は同じシナリオを書き、同じ dump 関数で同じ JSON になることを確かめる。
// C++ が書いた <dir> を Node が読めることは CI (native.yml) でこの dump を走らせて確かめる。
//
// 封緘は nonce が毎回変わるので、blob は長さだけを、中身は開いた平文の SHA-256 を比べる。
// 鍵ファイルで生成された鍵は乱数なので、ID と鍵の形だけを確かめて置き換える。
import { createHash } from 'node:crypto';
import { copyFileSync, mkdirSync, readdirSync, readFileSync, rmSync } from 'node:fs';
import { join } from 'node:path';
import Database from 'better-sqlite3';
import {
  getSyncState,
  listCredentials,
  listDueOutbox,
  deferOutbox,
  acknowledgeOutbox,
  enqueueOutbox,
  listFacePhotoUserIds,
  listFaceUserIds,
  openDb,
  recordFaceEvent,
  recordVerificationIssued,
  rotateFaceEvents,
  setSyncState,
  updateCredentialCounter,
  upsertCredential,
  upsertFaceTemplate,
  countStaffOverridesSince,
  countFaceSubjectRows,
} from '../../server/db.ts';
import { loadLocalFaceKeys, sealFaceValue, type LocalFaceKeys } from '../../server/face/local-key.ts';
import {
  activateFaceTemplate,
  readFacePhoto,
  readFaceTemplate,
  storeFaceConsentCopy,
  storeFacePhoto,
  storeFaceTemplate,
} from '../../server/face/local-store.ts';
import { buildFaceRoster } from '../../server/face/template-roster.ts';
import { findFaceMatch } from '../../server/face/matcher.ts';
import { pullFaceConsents, pullFaceRevocations, revocationSince } from '../../server/face/revocation-sync.ts';
import { runFaceBackup } from '../../server/face/backup.ts';

const FIXTURE_DIR = new URL('../../native/tests/fixtures/stage2/', import.meta.url);
const KEYS_INITIAL = new URL('keys-initial.json', FIXTURE_DIR);
const DB_NAME = 'ostiarius.db';
const KEY_FILE = 'face-keys.json';
const BACKUP_DIR = 'backup';
const FIXED_KEY_IDS = new Set(['tpl-old', 'tpl-cur']);

export const T0 = 1797235200000; // 2026-12-14T08:00:00Z
const DAY = 86_400_000;
const MODEL = 'arcface-r100';

let now = T0;
Date.now = () => now;

/** 両言語で同じ値になる埋め込み (すべて float32 で正確に表せる)。 */
function embedding(seed: number): Float32Array {
  const out = new Float32Array(512);
  for (let i = 0; i < 512; i += 1) out[i] = (((i * 37 + seed * 11) % 101) - 50) / 64;
  return out;
}

function bytes(length: number, step: number): Buffer {
  const out = Buffer.alloc(length);
  for (let i = 0; i < length; i += 1) out[i] = (i * step) & 0xff;
  return out;
}

function sha256(data: Uint8Array): string {
  return createHash('sha256').update(data).digest('hex');
}

function floatBytes(value: Float32Array): Buffer {
  return Buffer.from(value.buffer, value.byteOffset, value.byteLength);
}

/** Cernere の応答の代わり (pullFaceRevocations / pullFaceConsents は fetch で取りに行く)。 */
function stubFetch(body: unknown): void {
  globalThis.fetch = (async () => new Response(JSON.stringify(body), { status: 200 })) as typeof fetch;
}

export const REVOCATIONS_BODY = {
  revocations: [
    { userId: 'u5', facilityId: 'fac-1', reason: 'withdrawn', at: T0 },
    { userId: 'ghost' },
    { nope: 1 },
    'junk',
  ],
};
export const CONSENTS_BODY = {
  consents: [
    { userId: 'u6', consentId: 'c-u6', policyVersion: 'face-local-v2', at: T0, revokedAt: T0 + 1 },
    { userId: 'u2', consentId: 'c-u2', at: T0 - 2000 },
    { userId: 'u1', consentId: 'c-u1', policyVersion: 'face-local-v2', at: T0 - 1000, revokedAt: 0 },
    { userId: '', consentId: 'c-x' },
    { userId: 'u7' },
  ],
};

async function writeScenario(dir: string): Promise<void> {
  mkdirSync(dir, { recursive: true });
  copyFileSync(KEYS_INITIAL, join(dir, KEY_FILE));

  now = T0 - 10 * DAY;
  const db = openDb(join(dir, DB_NAME));
  recordFaceEvent(db, { outcome: 'issued', subjectUser: 'old-user', method: 'face' });

  now = T0;
  const keys = loadLocalFaceKeys(dir); // 写真鍵が無いので生成して書き戻す
  storeFaceTemplate(db, keys, {
    userId: 'u1', facilityId: 'fac-1', template: embedding(1), modelId: MODEL, quality: 0.875,
    state: 'active', consentId: 'c-u1', enrolledBy: 'staff-1',
  });
  storeFaceConsentCopy(db, { userId: 'u1', consentId: 'c-u1', policyVersion: 'face-local-v2', at: T0 - 1000 });
  storeFacePhoto(db, keys, { userId: 'u1', facilityId: 'fac-1', bytes: bytes(300, 7), contentType: 'image/jpeg', consentId: 'c-u1' });

  now = T0 + 1000;
  storeFaceTemplate(db, keys, {
    userId: 'u2', facilityId: 'fac-1', template: embedding(2), modelId: MODEL, quality: 0.5,
    state: 'pending', version: 5, enrolledAt: T0 - 5000,
  });
  storeFacePhoto(db, keys, { userId: 'u2', facilityId: 'fac-1', bytes: bytes(64, 13), contentType: 'image/png', createdAt: T0 - 6000 });
  activateFaceTemplate(db, 'u2');
  activateFaceTemplate(db, 'nobody');

  // 過去鍵で封緘された行 (鍵の世代交代後も読めること)。
  const old = keys.byId('tpl-old');
  if (!old) throw new Error('tpl-old missing');
  upsertFaceTemplate(db, {
    userId: 'u3', facilityId: 'fac-2', templateEnc: sealFaceValue(old, floatBytes(embedding(3))), keyId: 'tpl-old',
    modelId: MODEL, quality: 0.25, version: 7, state: 'active', consentId: 'c-u3', enrolledAt: T0 - 10,
  });
  storeFaceConsentCopy(db, { userId: 'u3', consentId: 'c-u3', policyVersion: 'face-local-v2', at: T0 - 400 * DAY });

  storeFaceTemplate(db, keys, { userId: 'u4', facilityId: 'fac-1', template: embedding(4), modelId: 'other-model', quality: 1, state: 'active' });
  storeFaceTemplate(db, keys, { userId: 'u5', facilityId: 'fac-1', template: embedding(5), modelId: MODEL, quality: 1, state: 'active' });
  storeFacePhoto(db, keys, { userId: 'u5', facilityId: 'fac-1', bytes: bytes(10, 3), contentType: 'image/jpeg' });
  storeFaceTemplate(db, keys, { userId: 'u6', facilityId: 'fac-1', template: embedding(6), modelId: MODEL, quality: 1, state: 'active' });
  storeFaceConsentCopy(db, { userId: 'u6', consentId: 'c-u6', policyVersion: 'face-local-v2', at: T0 });

  const sync = { db, baseUrl: 'https://cernere.invalid', serviceToken: async () => 'token', facilityId: 'fac-1' };
  stubFetch(REVOCATIONS_BODY);
  await pullFaceRevocations(sync, now);
  stubFetch(CONSENTS_BODY);
  await pullFaceConsents(sync);

  now = T0 + 2000;
  storeFaceTemplate(db, keys, {
    userId: 'u1', facilityId: 'fac-1', template: embedding(11), modelId: MODEL, quality: 0.9375,
    state: 'active', consentId: 'c-u1', enrolledBy: 'staff-2',
  });

  recordFaceEvent(db, { outcome: 'issued', method: 'face', subjectUser: 'u1', score: 0.91, liveness: 0.8, sessionId: 's-0' });
  recordFaceEvent(db, { outcome: 'rejected', method: 'face', subjectUser: 'u2', score: 0.3, reason: 'low_score' });
  recordFaceEvent(db, { kind: 'staff_override', outcome: 'issued', actorUser: 'staff-1', subjectUser: 'u2', reason: 'manual' });
  recordFaceEvent(db, { kind: 'enroll', outcome: 'stored', actorUser: 'staff-1', subjectUser: 'u1' });
  recordVerificationIssued(db, { method: 'passkey', subjectUser: 'u9', sessionId: 's-1' });
  recordVerificationIssued(db, { method: 'password', subjectUser: 'u8' });

  now = T0 + 3000;
  enqueueOutbox(db, 'aedilis', '{"a":1}');
  enqueueOutbox(db, 'cernere', '{"b":"ユーザー"}');
  enqueueOutbox(db, 'cernere', '{"c":3}');
  const due = listDueOutbox(db, now);
  deferOutbox(db, due[0]);
  deferOutbox(db, { ...due[0], attempts: 9 });
  acknowledgeOutbox(db, due[1].id);

  upsertCredential(db, { userId: 'u1', credentialId: 'cred-a', publicKey: 'pk-a', counter: 5, transports: ['usb', 'nfc'], roles: ['student'] });
  now = T0 + 4000;
  upsertCredential(db, { userId: 'u1', credentialId: 'cred-a', publicKey: 'pk-a2', counter: 3, transports: ['internal'] });
  now = T0 + 4500;
  upsertCredential(db, { userId: 'u2', credentialId: 'cred-b', publicKey: 'pk-b', counter: 0, transports: [], roles: ['staff', 'ad"min\\'] });
  updateCredentialCounter(db, 'cred-b', 9);
  setSyncState(db, 'custom', 'x');

  now = T0 + 5000;
  rotateFaceEvents(db, 7);

  const backupOptions = { backupDir: join(dir, BACKUP_DIR), dataDir: dir, generations: 1 };
  await runFaceBackup(db, { ...backupOptions, backupDir: dir }, now);
  await runFaceBackup(db, backupOptions, T0 + 5000);
  await runFaceBackup(db, backupOptions, T0 + 86_400_123);
  db.close();
}

type Cell = [string, unknown];

/** 生成鍵の ID は乱数なので形だけ確かめて置き換える。 */
function normalizeKeyId(keyId: string): string {
  if (FIXED_KEY_IDS.has(keyId)) return keyId;
  const match = /^(tpl|pho)-[0-9a-f]{16}$/.exec(keyId);
  return match ? `${match[1]}-<generated>` : `<bad ${keyId}>`;
}

function dumpTables(db: Database.Database): Record<string, Record<string, Cell>[]> {
  const tables = db.prepare<[], { name: string }>(
    "SELECT name FROM sqlite_master WHERE type='table' ORDER BY name",
  ).all();
  const out: Record<string, Record<string, Cell>[]> = {};
  for (const { name } of tables) {
    const columns = db.prepare<[], { name: string }>(`PRAGMA table_info("${name}")`).all().map((column) => column.name);
    const select = columns.map((column) => `typeof("${column}"), "${column}"`).join(', ');
    const rows = db.prepare(`SELECT ${select} FROM "${name}" ORDER BY rowid`).raw().all() as unknown[][];
    out[name] = rows.map((row) => {
      const record: Record<string, Cell> = {};
      columns.forEach((column, index) => {
        const type = row[index * 2] as string;
        const value = row[index * 2 + 1];
        const shown = type === 'blob' ? (value as Buffer).length
          : column === 'key_id' && typeof value === 'string' ? normalizeKeyId(value) : value;
        record[column] = [type, shown];
      });
      return record;
    });
  }
  return out;
}

function normalizeKeyFile(text: string): unknown {
  const file = JSON.parse(text) as { keys?: Record<string, unknown>[] } & Record<string, unknown>;
  const keys = (file.keys ?? []).map((entry) => {
    if (FIXED_KEY_IDS.has(entry.keyId as string)) return entry;
    const keyId = String(entry.keyId);
    const prefix = entry.purpose === 'template' ? 'tpl' : 'pho';
    const key = Buffer.from(String(entry.key), 'base64');
    return {
      ...entry,
      keyId: new RegExp(`^${prefix}-[0-9a-f]{16}$`).test(keyId) ? `${prefix}-<generated>` : `<bad ${keyId}>`,
      key: key.length === 32 && key.toString('base64') === entry.key ? '<generated 32 bytes>' : `<bad ${String(entry.key)}>`,
    };
  });
  return { ...file, keys };
}

function generatedKeyId(keys: LocalFaceKeys, keyId: string): string {
  if (FIXED_KEY_IDS.has(keyId)) return keyId;
  const key = keys.byId(keyId);
  return key ? `${key.purpose === 'template' ? 'tpl' : 'pho'}-<generated>` : `<unknown ${keyId}>`;
}

export async function dump(dir: string): Promise<unknown> {
  const keyText = readFileSync(join(dir, KEY_FILE), 'utf8');
  const keys = loadLocalFaceKeys(dir);
  const db = new Database(join(dir, DB_NAME), { fileMustExist: true });
  try {
    const schema = db.prepare('SELECT type, name, tbl_name, sql FROM sqlite_master ORDER BY name').all();
    const templates = listFaceUserIds(db).map((userId) => {
      const read = readFaceTemplate(db, keys, userId);
      if (!read) return { userId, readable: false };
      return {
        userId,
        keyId: generatedKeyId(keys, read.row.key_id),
        state: read.row.state,
        version: read.row.version,
        embeddingSha256: sha256(floatBytes(read.embedding)),
      };
    });
    const photos = listFacePhotoUserIds(db).map((userId) => {
      const photo = readFacePhoto(db, keys, userId);
      if (!photo) return { userId, readable: false };
      return { userId, contentType: photo.contentType, createdAt: photo.createdAt, sha256: sha256(photo.bytes) };
    });
    const roster = buildFaceRoster(db, keys, MODEL, T0 + 5000);
    const probe = embedding(11);
    probe[0] += 0.5;
    const match = findFaceMatch(probe, roster);
    const backupDir = join(dir, BACKUP_DIR);
    const backups = readdirSync(backupDir).sort().map((name) => {
      const copy = new Database(join(backupDir, name), { fileMustExist: true });
      try {
        return { name, tables: dumpTables(copy) };
      } finally {
        copy.close();
      }
    });
    return {
      keyFile: normalizeKeyFile(keyText),
      currentKeys: { template: generatedKeyId(keys, keys.template.keyId), photo: generatedKeyId(keys, keys.photo.keyId) },
      schema,
      tables: dumpTables(db),
      api: {
        templates,
        photos,
        roster: { userIds: roster.userIds, embeddings: roster.embeddings.map((value) => sha256(floatBytes(value))) },
        match,
        revocationSince: revocationSince(db, undefined, T0 + 5000),
        revocationSinceDefault: getSyncState(db, 'missing') ?? null,
        customState: getSyncState(db, 'custom'),
        credentials: listCredentials(db),
        dueOutbox: listDueOutbox(db, T0 + DAY),
        staffOverrides: countStaffOverridesSince(db, 'staff-1', T0),
        u2Rows: countFaceSubjectRows(db, 'u2'),
        u5Rows: countFaceSubjectRows(db, 'u5'),
      },
      backups,
    };
  } finally {
    db.close();
  }
}

async function main(): Promise<void> {
  const [mode, dir] = process.argv.slice(2);
  // 鍵生成・バックアップの運用ログは dump を汚さないよう stderr へ。
  console.log = (...args: unknown[]) => console.error(...args);
  if (mode === 'write' && dir) {
    await writeScenario(dir);
  } else if (mode === 'dump' && dir) {
    process.stdout.write(`${JSON.stringify(await dump(dir), null, 2)}\n`);
  } else if (mode === 'fixture') {
    const target = new URL('node/', FIXTURE_DIR).pathname;
    rmSync(target, { recursive: true, force: true });
    await writeScenario(target);
    const { writeFileSync } = await import('node:fs');
    writeFileSync(new URL('expected-dump.json', FIXTURE_DIR), `${JSON.stringify(await dump(target), null, 2)}\n`);
    process.stderr.write('wrote native/tests/fixtures/stage2/{node/,expected-dump.json}\n');
  } else {
    process.stderr.write('usage: stage2-roundtrip.ts write <dir> | dump <dir> | fixture\n');
    process.exitCode = 2;
  }
}

await main();
