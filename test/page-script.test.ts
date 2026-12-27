import { runInNewContext, Script } from 'node:vm';
import { Hono } from 'hono';
import { describe, expect, it } from 'vitest';

import { IdentitySessionStore } from '../server/identity-session-store.ts';
import type { KioskAuthorization } from '../server/kiosk-authorization.ts';
import { makeKioskRouter } from '../server/routes/kiosk.ts';
import { makeMobileCheckinRouter } from '../server/routes/mobile-checkin.ts';

const KIOSK_PATH = '/kiosk';
const MOBILE_PATH = '/mobile-checkin';

/** 画面の script は文字列で組み立てるので、型の検査では構文の誤りが見つからない。描いた結果を解析して確かめる。 */
async function pageScripts(router: Hono, path: string): Promise<string[]> {
  const html = await (await router.request(path)).text();
  return [...html.matchAll(/<script[^>]*>([\s\S]*?)<\/script>/g)].map((match) => match[1] ?? '');
}

function kiosk(): Hono {
  const authorization = { isAuthorized: () => true } as unknown as KioskAuthorization;
  return makeKioskRouter({ authorization, pwaOrigin: '', sessions: new IdentitySessionStore() });
}

function mobile(): Hono {
  return makeMobileCheckinRouter({
    wifiSsid: '', wifiPassword: '', aedilisBaseUrl: 'http://aedilis.invalid', sessionCheckinEnabled: true,
    passwordCheckinEnabled: true, loginDeps: undefined as never,
  });
}

/** 画面の script から関数の宣言を一つ取り出す。 */
function declaration(script: string, name: string): string {
  const start = script.indexOf(`function ${name}(`);
  const end = script.indexOf('\n}', start);
  if (start < 0 || end < 0) throw new Error(`関数が無い: ${name}`);
  return script.slice(start, end + '\n}'.length);
}

describe('画面の script', () => {
  it.each([
    [KIOSK_PATH, kiosk],
    [MOBILE_PATH, mobile],
  ])('%s の script を解析できる', async (path, router) => {
    const scripts = await pageScripts(router(), path);
    expect(scripts.length).toBeGreaterThan(0);
    for (const script of scripts) expect(() => new Script(script)).not.toThrow();
  });

  it('受付端末の画面は、パスキーの応答を base64url にして元に戻せる', async () => {
    const [script = ''] = await pageScripts(kiosk(), KIOSK_PATH);
    // base64 で `+` と `/` と `=` が出る並び。
    const bytes = [0xfb, 0xff, 0xbf, 0xfe];
    const source = `${declaration(script, 'base64UrlToBytes')}\n${declaration(script, 'bytesToBase64Url')}
      const encoded = bytesToBase64Url(new Uint8Array(bytes));
      ({ encoded, decoded: [...base64UrlToBytes(encoded)] })`;
    const result = runInNewContext(source, { atob, btoa, bytes, Uint8Array }) as { encoded: string; decoded: number[] };
    expect(result.encoded).toBe(Buffer.from(bytes).toString('base64url'));
    expect([...result.decoded]).toEqual(bytes);
  });
});
