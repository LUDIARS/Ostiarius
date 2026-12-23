// 段4: QR コード (qrcode npm) の答えを native/tests/fixtures/qr.json に書く。C++ 版 (native/src/qr) と突き合わせる。
//
//   npx tsx scripts/native/qr-fixtures.ts fixture                fixture を書き直す
//   npx tsx scripts/native/qr-fixtures.ts check                  fixture が今の Node 版の答えと同じか確かめる
//   npx tsx scripts/native/qr-fixtures.ts random <seed> <count>  乱数の入力の答えを標準出力へ書く (CI の突き合わせ)
//   npx tsx scripts/native/qr-fixtures.ts pixels <png> <text>    C++ 版の PNG を復号し、Node 版の PNG と同じ画素か確かめる

import { createHash } from 'node:crypto';
import { readFileSync, writeFileSync } from 'node:fs';
import { isDeepStrictEqual } from 'node:util';
import { PNG } from 'pngjs';
import { create, toBuffer, toString } from 'qrcode';

const FIXTURE = new URL('../../native/tests/fixtures/qr.json', import.meta.url);
interface Case { text: string; answer: { version: number; mask: number; svgSha256: string } | { error: true } }

async function answer(text: string): Promise<Case['answer']> {
  try {
    const { version, maskPattern } = create(text, {});
    const svg = await toString(text, { type: 'svg' });
    return { version, mask: maskPattern!, svgSha256: createHash('sha256').update(svg).digest('hex') };
  } catch {
    return { error: true };
  }
}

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

/** 数字・英大文字・その他が混ざる長さの違う塊をつなぐ (方式の切り替えの損得が分かれるように)。 */
function randomText(random: () => number): string {
  const kinds = ['0123456789', 'ABCXYZ $%*+-./:', 'abcxyz_?=&;', 'あ漢é😀'].map((letters) => [...letters]);
  const longest = random() < 0.1 ? 400 : random() < 0.5 ? 25 : 8;
  return Array.from({ length: 1 + Math.floor(random() * 6) }, () => {
    const letters = kinds[Math.floor(random() * kinds.length)]!;
    return Array.from({ length: 1 + Math.floor(random() * longest) }, () => letters[Math.floor(random() * letters.length)]).join('');
  }).join('');
}

const FIXED = [
  '', '1', 'A', 'a', 'あ', '0123456789', 'HELLO WORLD', 'https://auth.example.ac.jp/profile#passkey',
  'https://glab.example.ac.jp/checkin?nonce=0f8fad5b-d9cb-469f-a165-70867728950e',
  'WIFI:S:Venue\\;WiFi;T:WPA;P:p\\:a\\,ss\\\\word;;', '7'.repeat(41), '7'.repeat(42),
  ...[14, 26, 42, 62, 84, 106, 122, 152, 180, 213, 666, 1370, 2331, 2332].map((length) => 'x'.repeat(length)),
  '9'.repeat(5596), '9'.repeat(5597), 'A'.repeat(3391), 'A'.repeat(3392),
];

const answered = (texts: string[]) => Promise.all(texts.map(async (text): Promise<Case> => ({ text, answer: await answer(text) })));
const lines = (cases: Case[]) => `[\n${cases.map((entry) => JSON.stringify(entry)).join(',\n')}\n]\n`;
const randomTexts = (seed: number, count: number) => {
  const random = prng(seed);
  return Array.from({ length: count }, () => randomText(random));
};

const [mode, first, second] = process.argv.slice(2);
if (mode === 'fixture') {
  writeFileSync(FIXTURE, lines(await answered([...FIXED, ...randomTexts(20261224, 150)])));
} else if (mode === 'check') {
  const cases = JSON.parse(readFileSync(FIXTURE, 'utf8')) as Case[];
  const now = await answered(cases.map((entry) => entry.text));
  if (!isDeepStrictEqual(now, cases)) throw new Error('qr.json が Node 版の答えと違う');
  console.log(`checked ${cases.length} cases`);
} else if (mode === 'random') {
  process.stdout.write(lines(await answered(randomTexts(Number(first), Number(second)))));
} else if (mode === 'pixels') {
  const ours = PNG.sync.read(readFileSync(first!));
  const theirs = PNG.sync.read(await toBuffer(second!, { type: 'png' }));
  if (ours.width !== theirs.width || ours.height !== theirs.height || !ours.data.equals(theirs.data)) throw new Error('PNG の画素が違う');
  console.log(`same pixels (${ours.width}x${ours.height})`);
} else {
  console.error('usage: qr-fixtures.ts fixture | check | random <seed> <count> | pixels <png> <text>');
  process.exitCode = 2;
}
