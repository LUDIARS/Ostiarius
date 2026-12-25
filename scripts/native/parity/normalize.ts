// 要求ごとに変わる値 (乱数・時刻・port) を、現れた順の目印に置き換える。Node 版と C++ 版の記録がそのまま比べられる形にする。

import { createHash, verify, type KeyObject } from 'node:crypto';
import { PNG } from 'pngjs';

const TIME_WINDOW_MS = 3 * 60 * 60 * 1000;
const DAY_MS = 24 * 60 * 60 * 1000;
/** 「n 日前」の時刻もこの範囲までは目印にする。 */
const MAX_DAYS = 400;
/** 時刻は要求からのずれだけを、この幅に丸めて残す (期限の長さの違いは見える)。 */
const TIME_STEP_MS = 10_000;
/** 顔の動作の指示は乱数で選ばれる。 */
const CHALLENGE_KINDS = new Set<unknown>(['blink', 'turn_left', 'turn_right', 'nod']);

export class Normalizer {
  private readonly seen = new Map<string, string>();
  private readonly counts = new Map<string, number>();

  constructor(private readonly publicKey: KeyObject, private readonly literals: () => ReadonlyArray<readonly [string, string]>) {}

  private mark(kind: string, value: string): string {
    const known = this.seen.get(value);
    if (known) return known;
    const next = (this.counts.get(kind) ?? 0) + 1;
    this.counts.set(kind, next);
    const name = `<${kind}#${next}>`;
    this.seen.set(value, name);
    return name;
  }

  text(value: string, at: number): string {
    const token = this.compactToken(value, at);
    if (token) return token;
    if (value.startsWith('{')) {
      try { return `<json ${JSON.stringify(this.value(JSON.parse(value), at))}>`; } catch { /* JSON でない文字列はそのまま比べる */ }
    }
    let out = value;
    for (const [from, to] of this.literals()) out = out.replaceAll(from, to);
    return out
      .replace(/\b\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}Z/g, (iso) => this.time(Date.parse(iso), at) ?? iso)
      // URL に入れた時刻 (`:` が `%3A`)。書き方の違いは見えるよう、印を分ける。
      .replace(/\b\d{4}-\d\d-\d\dT\d\d%3A\d\d%3A\d\d\.\d{3}Z/g, (iso) => { const mark = this.time(Date.parse(decodeURIComponent(iso)), at); return mark ? `uri${mark}` : iso; })
      .replace(/\b1\d{12}\b/g, (digits) => this.time(Number(digits), at) ?? digits)
      .replace(/\bostiarius-(\d{4})(\d\d)(\d\d)T(\d\d)(\d\d)(\d\d)Z\.db/g, (file, ...parts: string[]) =>
        `ostiarius-${this.time(Date.parse(`${parts.slice(0, 3).join('-')}T${parts.slice(3, 6).join(':')}Z`), at) ?? file}.db`)
      .replace(/(nonce-|nonce=")([A-Za-z0-9+/]{22}==)/g, (_, before: string, nonce: string) => before + this.mark('csp', nonce))
      .replace(/[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}/g, (id) => this.mark('uuid', id))
      .replace(/(?<![A-Za-z0-9_-])[A-Za-z0-9_-]{43}(?![A-Za-z0-9_-])/g, (id) => this.mark('random', id));
  }

  /** `payload.signature` は署名を確かめて中身を開く。 */
  private compactToken(value: string, at: number): string | null {
    const match = /^([A-Za-z0-9_-]{20,})\.([A-Za-z0-9_-]{86})$/.exec(value);
    if (!match) return null;
    const isValid = verify(null, Buffer.from(match[1]!), this.publicKey, Buffer.from(match[2]!, 'base64url'));
    const payload = JSON.parse(Buffer.from(match[1]!, 'base64url').toString('utf8')) as unknown;
    return `<signed ${isValid ? 'valid' : 'INVALID'} ${JSON.stringify(this.value(payload, at))}>`;
  }

  /** 要求の時刻から数日・数秒ずれた時刻なら、そのずれ。 */
  private time(value: number, at: number): string | null {
    const days = Math.round((value - at) / DAY_MS);
    const rest = value - at - days * DAY_MS;
    if (!Number.isInteger(value) || Math.abs(days) > MAX_DAYS || Math.abs(rest) >= TIME_WINDOW_MS) return null;
    return `<time ${days ? `${days}d ` : ''}${Math.round(rest / TIME_STEP_MS) * (TIME_STEP_MS / 1000)}s>`;
  }

  /** キーの順も残す (JSON の書式も外部契約なので)。 */
  value(value: unknown, at: number): unknown {
    if (typeof value === 'string') return this.text(value, at);
    if (typeof value === 'number') return this.time(value, at) ?? value;
    if (Array.isArray(value)) return value.map((entry) => this.value(entry, at));
    if (value && typeof value === 'object') return Object.entries(value).map(([key, entry]) => [key, key === 'kind' && CHALLENGE_KINDS.has(entry) ? '<challenge>' : this.value(entry, at)]);
    return value;
  }

  body(bytes: Buffer, contentType: string, at: number): unknown {
    if (contentType === 'image/png') {
      const image = PNG.sync.read(bytes);
      return `png ${image.width}x${image.height} ${createHash('sha256').update(image.data).digest('hex')}`;
    }
    const text = bytes.toString('utf8');
    if (text === '') return '';
    if (contentType.startsWith('application/json')) {
      const parsed = JSON.parse(text) as unknown;
      // JSON.stringify と同じ書式で書かれていること。
      return { json: this.value(parsed, at), canonical: JSON.stringify(parsed) === text };
    }
    return this.text(text, at);
  }
}
