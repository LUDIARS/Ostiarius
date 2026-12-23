// 要求ごとに変わる値 (乱数・時刻・port) を、現れた順の目印に置き換える。Node 版と C++ 版の記録がそのまま比べられる形にする。

import { createHash, verify, type KeyObject } from 'node:crypto';
import { PNG } from 'pngjs';

const TIME_WINDOW_MS = 3 * 60 * 60 * 1000;
/** 時刻は要求からのずれだけを、この幅に丸めて残す (期限の長さの違いは見える)。 */
const TIME_STEP_MS = 10_000;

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
    let out = value;
    for (const [from, to] of this.literals()) out = out.replaceAll(from, to);
    return out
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

  /** キーの順も残す (JSON の書式も外部契約なので)。 */
  value(value: unknown, at: number): unknown {
    if (typeof value === 'string') return this.text(value, at);
    if (typeof value === 'number' && Number.isInteger(value) && Math.abs(value - at) < TIME_WINDOW_MS) {
      return `<time ${Math.round((value - at) / TIME_STEP_MS) * (TIME_STEP_MS / 1000)}s>`;
    }
    if (Array.isArray(value)) return value.map((entry) => this.value(entry, at));
    if (value && typeof value === 'object') return Object.entries(value).map(([key, entry]) => [key, this.value(entry, at)]);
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
