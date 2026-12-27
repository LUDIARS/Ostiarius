// 段5: 要求とは別に動く外部連携 — passkey の同期・Cernere の学生プロフィール (WebSocket)・Aedilis への自己登録・送れなかったものの再送・
// 顔データの施設内バックアップ・起動ログ。

import { createPrivateKey, createPublicKey } from 'node:crypto';
import { mkdirSync, readdirSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { isDeepStrictEqual } from 'node:util';
import Database from 'better-sqlite3';
import { signAttestation } from '../../../server/attestation.ts';
import { enqueueOutbox } from '../../../server/db.ts';
import { PASSKEY_EXPORT, type Scenario, type Side, type UpstreamHandler, type World } from './harness.ts';
import { aedilisEnv, FACILITY_ID, nonce, recorded, world } from './scenarios-checkin.ts';
import { withFaces } from './scenarios-identity.ts';
import type { ProjectMessage } from './project-socket.ts';

const projectEnv = { CERNERE_PROJECT_CLIENT_ID: 'project-client', CERNERE_PROJECT_CLIENT_SECRET: 'project-secret' };
const LOGIN = 'POST /api/auth/login';
/** 再送の間隔 (Aedilis 30 秒・同意撤回 60 秒) と自己登録のやり直し (5 秒 × 3) を待つ長さ。 */
const RETRY_WAIT_MS = 75_000;

/** service token と WebSocket の両方が使う project のログイン。来た順は決まらないので、中身の種類だけを記録する。 */
const projectLogins = (side: Side) => [...new Set(side.upstream.background.filter(({ path }) => path === '/api/auth/login').map(({ body }) => body))];

async function profiles(side: Side): Promise<void> {
  const { project } = side.upstream;
  const checkin = async (label: string, reply: (message: ProjectMessage) => void): Promise<void> => {
    project.onMessage = reply;
    const before = project.messages.length;
    await side.request(label, '/checkin/session', { json: { accessToken: 'good' }, headers: { 'x-ostiarius-nonce': await nonce(side) } });
    side.record(`${label}: Cernere が受けた要求`, project.messages.slice(before));
  };
  const answer = (message: Record<string, unknown>) => (request: ProjectMessage) => project.send(JSON.stringify({ request_id: request.request_id, ...message }));
  side.upstream.on('GET /api/auth/me', () => ({ body: { id: 'user-7' } }));

  // 起動時はログインの答えがまだ無い (404)。5 秒後のやり直しでは WebSocket が 503、その次でつながる。
  await checkin('つながる前', () => {});
  project.isOpen = false;
  side.upstream.on(LOGIN, () => ({ body: { accessToken: 'project-token', expiresIn: 3600 } }));
  await side.until('最初の WebSocket', () => project.upgrades.length > 0);
  project.isOpen = true;
  await side.until('つなぎ直し', () => side.log.includes('project WS connected'));
  side.record('接続の要求', project.upgrades.map(({ path, headers }) => [path, headers['sec-websocket-protocol']]));
  side.record('project のログイン', projectLogins(side));

  const row = { department_name: 'ゲーム"学部', grade: 2, name: '氏名', desired_job: 'x' };
  await checkin('成功', answer({ type: 'module_response', payload: row }));
  for (const grade of ['3', ' 1.5 ', '二', '', null, true, 1e21]) await checkin(`grade ${JSON.stringify(grade)}`, answer({ type: 'module_response', payload: { ...row, grade } }));
  await checkin('列の型が違う', answer({ type: 'module_response', payload: { department_name: 5, grade: 1, name: [] } }));
  await checkin('進路だけ', answer({ type: 'module_response', payload: { department_name: null, desired_job: 'y' } }));
  for (const payload of [{ department_name: null, grade: null, name: null, desired_job: null }, null, [], 'x', undefined]) await checkin(`行なし ${JSON.stringify(payload)}`, answer({ type: 'module_response', payload }));
  await checkin('エラー', answer({ type: 'error', code: 'forbidden', message: '読めません' }));
  await checkin('文言の無いエラー', answer({ type: 'error', message: 5 }));
  await checkin('知らない種類', answer({ type: 'other' }));
  await checkin('種類なし', answer({}));
  await checkin('関係ない電文のあとで成功', (request) => {
    project.send('{');
    project.send(JSON.stringify({ type: 'module_response', request_id: 'other', payload: row }));
    project.send(JSON.stringify({ type: 'module_response', payload: row }));
    project.send(JSON.stringify({ type: 'error', request_id: request.request_id, message: 'binary' }), 'binary');
    answer({ type: 'module_response', payload: { ...row, grade: 9 } })(request);
  });
  const before = project.messages.length;
  for (const ts of [1, null, 'x', undefined]) project.send(JSON.stringify({ type: 'ping', ts }));
  await side.until('pong', () => project.messages.length >= before + 4);
  side.record('pong', project.messages.slice(before));

  await checkin('答える前に切断', () => project.close(1011));
  await checkin('切断の直後', () => {});
  await side.until('切断後の再接続', () => side.log.split('project WS connected').length > 2);
  await checkin('再接続のあと', answer({ type: 'module_response', payload: row }));
  await checkin('答えが来ない', () => {});
  await checkin('時間切れのあと', answer({ type: 'module_response', payload: row }));
  // つながらなかったときの行は、理由の文言が WebSocket の実装ごとに違うので比べない。
  const lines = side.log.split(/\r?\n/);
  side.record('つながったあとのログ', lines.slice(lines.findIndex((line) => line.includes('project WS connected'))).filter((line) => /project WS|profile 取得失敗/.test(line)).sort());
}

const isExport = ({ path }: { path: string }): boolean => path.split('?')[0] === PASSKEY_EXPORT;

/** 定期の passkey 同期。1 秒ごとに来るので、答えを替えてから 2 回ぶん待てば、替えたあとの答えが必ず 1 回は入る。 */
async function passkeySync(side: Side): Promise<void> {
  const credential = { userId: 'user-1', credentialId: 'cred-1', publicKey: 'key-1', counter: 4, transports: ['usb'], roles: ['student', 'staff'] };
  const count = () => side.upstream.background.filter(isExport).length;
  const sync = async (label: string, reply: ReturnType<UpstreamHandler>): Promise<void> => {
    side.upstream.on(`GET ${PASSKEY_EXPORT}`, () => reply);
    const target = count() + 2;
    await side.until(label, () => count() >= target);
    side.recordRows(label, 'SELECT user_id, credential_id, public_key, counter, transports, roles FROM credentials ORDER BY credential_id');
  };
  side.upstream.on(LOGIN, () => ({ body: { accessToken: 'service-token', expiresIn: 3600 } }));
  await sync('適用', { body: { credentials: [credential, { userId: 'user-2', credentialId: 'cred-2', publicKey: 'key-2' }] } });
  await sync('更新と、読めない行', { body: { credentials: [{ ...credential, counter: 9, roles: [] }, null, 5, {}, { ...credential, credentialId: '' }, { userId: 'user-3', credentialId: 'cred-3' },
    { userId: 'user-4', credentialId: 'cred-4', publicKey: 'key-4', counter: 'x', transports: 'usb', roles: null }] } });
  await sync('500 では前の内容のまま', { status: 500, body: { credentials: [] } });
  await sync('JSON でない', { raw: '<html>' });
  await sync('一覧が無い', { body: {} });
  await sync('一覧が空でも消さない', { body: { credentials: [] } });
  side.record('project のログイン', projectLogins(side));
  side.record('同期の結果', [...new Set(side.log.split(/\r?\n/).filter((line) => /passkey sync ok|HTTP 500/.test(line)))].sort());
  side.record('最後の要求の token', side.upstream.background.filter(isExport).at(-1)!.headers.authorization);
}

const REGISTER = 'POST /api/admin/gateways';
const PROVISION_LOG = ['[ostiarius] 公開鍵', '[ostiarius] gateway token', '[ostiarius] 自己登録', '[ostiarius] AEDILIS_BASE_URL', '[ostiarius] ──', '-----'];

type Listed = (row: Record<string, unknown>) => { status: number; body: unknown };
/** 待ち受けのあとの自己登録。listed は、登録済みの行を受けて一覧の答えを作る。答えは起動の前に決めておく。 */
const registration = (label: string, reply: { status: number; body?: unknown; raw?: string }, log: string, listed?: Listed): Scenario => {
  const base = world({ ...aedilisEnv, AEDILIS_ADMIN_TOKEN: 'aedilis-admin-token', OSTIARIUS_LABEL: '会場 "A"' });
  const row = { lan_id: 'venue-lan', facility_id: FACILITY_ID, public_key_pem: createPublicKey(base.privateKeyPem).export({ type: 'spki', format: 'pem' }) };
  const upstream: Record<string, UpstreamHandler> = { [REGISTER]: () => reply };
  if (listed) upstream['GET /api/admin/gateways'] = () => listed(row);
  return {
    name: `自己登録 (${label})`,
    world: { ...base, upstream },
    run: async (side) => {
      await side.until(log, () => side.log.includes(log), RETRY_WAIT_MS);
      side.recordRequests('Aedilis が受けた要求', '/api/admin/gateways');
      side.recordLog('ログ', PROVISION_LOG);
    },
  };
};

const purposes = ['attendance', 'registration'] as const;
/** 送れなかった出席と同意撤回を積んだ DB。 */
function withOutbox(base: World): World {
  return {
    ...base,
    seed: (db, dataDir) => {
      base.seed(db, dataDir);
      const key = createPrivateKey(base.privateKeyPem);
      const sign = (purpose: (typeof purposes)[number]) => signAttestation({ sub: 'student-1', placeId: FACILITY_ID, lanId: 'venue-lan', nonce: 'n', issuedAt: 1, method: 'face', assurance: 'high', purpose } as never, key);
      for (const purpose of purposes) enqueueOutbox(db, 'aedilis:attest', JSON.stringify({ attestation: sign(purpose) }));
      enqueueOutbox(db, 'aedilis:attest', '{');
      enqueueOutbox(db, 'cernere:face-consent-revoke', JSON.stringify({ userId: 'student-1', consentId: 'c1', revokedBy: 'staff-1' }));
      enqueueOutbox(db, 'cernere:face-consent-revoke', JSON.stringify({ userId: 'student-2' }));
      enqueueOutbox(db, 'cernere:face-consent-revoke', JSON.stringify({ userId: '' }));
      enqueueOutbox(db, 'other:target', '{}');
      db.prepare('UPDATE outbox SET next_at = 0').run();
    },
  };
}

async function retries(side: Side): Promise<void> {
  side.upstream.on(LOGIN, () => ({ body: { accessToken: 'service-token', expiresIn: 3600 } }));
  side.upstream.on('POST /api/checkin/gateway-verify', () => ({ status: 503, body: {} }));
  side.upstream.on('POST /api/identity/face-consent/revoke', ({ body }) => (body.includes('student-1') ? { body: { ok: true } } : { status: 500, body: {} }));
  const count = (path: string) => side.upstream.requests.filter((received) => received.path === path).length;
  await side.until('出席の再送', () => count('/api/checkin/gateway-verify') >= 1, RETRY_WAIT_MS);
  side.upstream.on('POST /api/checkin/gateway-verify', recorded);
  await side.until('同意撤回の再送', () => count('/api/identity/face-consent/revoke') >= 2, RETRY_WAIT_MS);
  await side.request('health', '/api/health');
  side.recordRequests('出席の再送', '/api/checkin/gateway-verify');
  side.recordRequests('同意撤回の再送', '/api/identity/face-consent/revoke');
  side.recordRows('残り', 'SELECT id, target, payload, attempts, CAST(next_at AS INTEGER) AS next_at FROM outbox ORDER BY id');
}

const BACKUP_TABLES = ['credentials', 'face_templates', 'face_photos', 'face_consents_copy'];

/** 書き出すと表の置き場所 (rootpage) は変わる。 */
const withoutPages = (rows: unknown[]) => rows.map((row) => ({ ...(row as object), rootpage: 0 }));

async function backup(side: Side): Promise<void> {
  const dir = join(side.dataDir, 'backup');
  await side.until('バックアップ', () => side.log.includes('バックアップを作成'));
  side.record('バックアップ先', readdirSync(dir).sort());
  const newest = readdirSync(dir).filter((name) => /^ostiarius-2\d/.test(name)).sort().at(-1)!;
  // 封緘した列は側ごとに違うので、自分の元の DB と同じ中身かを見る。
  const [copy, source] = [join(dir, newest), join(side.dataDir, 'ostiarius.db')].map((file) => {
    const db = new Database(file, { readonly: true });
    try { return ['sqlite_master', ...BACKUP_TABLES].map((table) => db.prepare(`SELECT * FROM ${table} ORDER BY 1, 2`).all()); } finally { db.close(); }
  });
  side.record('表ごとの行数', copy!.map((rows) => rows.length));
  side.record('元の DB と同じ', isDeepStrictEqual(copy!.map(withoutPages), source!.map(withoutPages)));
  side.record('ログ', side.log.split(/\r?\n/).filter((line) => line.includes('バックアップ')).map((line) => line.replace(/\d+ bytes/, '<n> bytes')));
}

const withOldBackups = (base: World): World => ({
  ...base,
  seed: (db, dataDir) => {
    base.seed(db, dataDir);
    const dir = join(dataDir, 'backup');
    mkdirSync(dir);
    for (let i = 1; i <= 8; i += 1) writeFileSync(join(dir, `ostiarius-2020010${i}T000000Z.db`), '');
    for (const name of ['other.db', 'ostiarius-note.txt', 'face-keys.json']) writeFileSync(join(dir, name), '');
  },
});

/** 警告 (stderr) と案内 (stdout) の届く順は決まらないので、並べてから比べる。 */
const startupLog: Scenario['run'] = async (side) => {
  await side.request('health', '/api/health');
  const isStartup = (line: string) => /^\[ostiarius\] (?!passkey|Cernere|顔データの封緘鍵|vantan_user project|同意|失効指示)|^-----/.test(line);
  side.record('起動ログ', side.log.split(/\r?\n/).filter(isStartup).sort());
};

export const externalScenarios = (): Scenario[] => [
  { name: 'passkey の同期', world: world({ ...projectEnv, OSTIARIUS_SYNC_INTERVAL_MS: '1000' }), run: passkeySync },
  { name: '再送', world: withOutbox(world({ ...aedilisEnv, ...projectEnv })), run: retries },
  { name: '学生プロフィール', world: world({ ...projectEnv, OSTIARIUS_LEGACY_METHODS: 'session' }), run: profiles },
  registration('成功', { status: 201, body: { ok: true } }, 'gateway token が'),
  registration('拒否', { status: 403, raw: `あ${'x'.repeat(300)}` }, '拒否されました'),
  registration('失敗', { status: 502, body: {} }, 'フォールバック'),
  registration('登録済み', { status: 500 }, '登録済みです', (row) => ({ status: 200, body: { items: [{ lan_id: 'other' }, row] } })),
  registration('場所が変わった', { status: 200, body: {} }, 'gateway token が', (row) => ({ status: 200, body: { items: [{ ...row, facility_id: 'moved' }] } })),
  registration('一覧の拒否', { status: 200, body: {} }, '拒否されました', () => ({ status: 401, body: { error: 'x' } })),
  { name: 'バックアップ', world: withOldBackups(withFaces(world({ OSTIARIUS_BACKUP_DIR: '{data}/backup' }))), run: backup },
  { name: 'バックアップ (データと同じ場所)', world: world({ OSTIARIUS_BACKUP_DIR: '{data}' }), run: async (side) => {
    await side.until('警告', () => side.log.includes('OSTIARIUS_BACKUP_DIR が'));
    side.record('ファイル', readdirSync(side.dataDir).filter((name) => /^ostiarius-/.test(name)));
  } },
  { name: '起動ログ', world: world({}), run: startupLog },
  { name: '起動ログ (全部の設定)', world: world({ ...aedilisEnv, ...projectEnv, OSTIARIUS_WIFI_SSID: 'Venue', OSTIARIUS_FACILITY_LAT: '35', OSTIARIUS_FACILITY_LON: '139', OSTIARIUS_FACILITY_RADIUS_M: '100' }), run: startupLog },
];
