// 段4: 画面 (HTML と inline script) を Node 版の描画結果から native/web/ へ書き出す。C++ 版はこれをそのまま配信する。
//
//   npx tsx scripts/native/export-web.ts write   書き出す
//   npx tsx scripts/native/export-web.ts check   書き出し済みのものが今の Node 版の描画と同じか確かめる
//
// 要求ごとに変わる所は `{{…}}` の目印にする: {{script_nonce}} (CSP nonce)・{{wifi_ssid}} (HTML エスケープ済みの SSID)・
// 簡易チェックインの画面は、設定で出し分ける部分を別ファイルに分ける。

import { mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { Hono } from 'hono';
import { IdentitySessionStore } from '../../server/identity-session-store.ts';
import type { KioskAuthorization } from '../../server/kiosk-authorization.ts';
import { makeKioskRouter } from '../../server/routes/kiosk.ts';
import { makeMobileCheckinRouter } from '../../server/routes/mobile-checkin.ts';

const WEB = new URL('../../native/web/', import.meta.url);
const SSID = 'SSID-MARKER';

async function render(router: Hono, path: string): Promise<string> {
  const response = await router.request(path);
  if (response.status !== 200) throw new Error(`${path}: ${response.status}`);
  return (await response.text()).replace(/(<script nonce=")[^"]+(">)/g, '$1{{script_nonce}}$2');
}

/** before と after に挟まれた部分と、その前後。 */
function cut(text: string, before: string, after: string): [string, string, string] {
  const start = text.indexOf(before);
  const end = text.indexOf(after, start + before.length);
  if (start < 0 || end < 0) throw new Error(`目印が無い: ${before}`);
  return [text.slice(0, start + before.length), text.slice(start + before.length, end), text.slice(end)];
}

const mobile = (wifiSsid: string, passwordCheckinEnabled: boolean) => render(makeMobileCheckinRouter({
  wifiSsid, wifiPassword: '', aedilisBaseUrl: 'http://aedilis.invalid', sessionCheckinEnabled: false, passwordCheckinEnabled,
  loginDeps: undefined as never,
}), '/mobile-checkin');

async function pages(): Promise<Record<string, string>> {
  const authorization = { isAuthorized: () => true } as unknown as KioskAuthorization;
  const kiosk = await render(makeKioskRouter({ authorization, pwaOrigin: '', sessions: new IdentitySessionStore() }), '/kiosk');
  // `<h1>…</h1>\n  <wifi>\n  <form>\n  <script>\n</body>`
  const title = '会場チェックイン</h1>\n  ';
  const [head, plain, foot] = cut(await mobile('', false), title, '\n</body>');
  const [, withForm] = cut(await mobile('', true), title, '\n</body>');
  const [, withWifi] = cut(await mobile(SSID, false), title, '\n</body>');
  const closed = plain.slice('\n  '.length, -'\n  '.length);
  const scriptAt = withForm.indexOf('\n  \n    <script');
  return {
    'kiosk.html': kiosk,
    'mobile-checkin.html': `${head}{{wifi_section}}\n  {{form_section}}\n  {{script_section}}${foot}`,
    'mobile-checkin.wifi.html': withWifi.slice(0, withWifi.length - plain.length).replace(SSID, '{{wifi_ssid}}'),
    'mobile-checkin.closed.html': closed,
    'mobile-checkin.form.html': withForm.slice('\n  '.length, scriptAt),
    'mobile-checkin.script.html': withForm.slice(scriptAt + '\n  '.length),
  };
}

const mode = process.argv[2];
if (mode !== 'write' && mode !== 'check') {
  console.error('usage: export-web.ts write | check');
  process.exit(2);
}
mkdirSync(WEB, { recursive: true });
for (const [name, text] of Object.entries(await pages())) {
  const file = new URL(name, WEB);
  if (mode === 'write') writeFileSync(file, text);
  else if (readFileSync(file, 'utf8') !== text) throw new Error(`native/web/${name} が Node 版の描画と違う。export-web.ts write で書き直す`);
}
console.log(`${mode}: ok`);
