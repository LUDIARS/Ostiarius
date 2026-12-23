// 偽の Cernere の `/ws/project` (WebSocket)。1 枚のフレームに収まる短い文字列だけを扱う。

import { createHash } from 'node:crypto';
import type { IncomingHttpHeaders, IncomingMessage } from 'node:http';
import type { Duplex } from 'node:stream';

const OPCODE = { text: 0x1, binary: 0x2, close: 0x8 };
const EXTENDED_LENGTH = 126;

export interface ProjectMessage { type?: string; request_id?: string; payload?: unknown; [key: string]: unknown }

function frame(opcode: number, payload: Buffer): Buffer {
  const header = payload.length < EXTENDED_LENGTH ? Buffer.from([0x80 | opcode, payload.length]) : Buffer.from([0x80 | opcode, EXTENDED_LENGTH, payload.length >> 8, payload.length & 0xff]);
  return Buffer.concat([header, payload]);
}

/** クライアントから届いた (マスク付きの) フレーム。足りなければ null。 */
function readFrame(bytes: Buffer): { opcode: number; payload: Buffer; size: number } | null {
  if (bytes.length < 2) return null;
  const short = bytes[1]! & 0x7f;
  const start = short === EXTENDED_LENGTH ? 4 : 2;
  if (bytes.length < start + 4) return null;
  const length = short === EXTENDED_LENGTH ? bytes.readUInt16BE(2) : short;
  const size = start + 4 + length;
  if (bytes.length < size) return null;
  const mask = bytes.subarray(start, start + 4);
  return { opcode: bytes[0]! & 0x0f, payload: Buffer.from(bytes.subarray(start + 4, size).map((byte, i) => byte ^ mask[i % 4]!)), size };
}

export class ProjectSocket {
  /** つないできた要求。 */
  readonly upgrades: Array<{ path: string; headers: IncomingHttpHeaders }> = [];
  readonly messages: ProjectMessage[] = [];
  /** false なら 503 で断る。 */
  isOpen = true;
  onMessage: (message: ProjectMessage) => void = () => {};
  private socket?: Duplex;

  accept(incoming: IncomingMessage, socket: Duplex): void {
    this.upgrades.push({ path: incoming.url!, headers: incoming.headers });
    socket.on('error', () => {});
    if (!this.isOpen) { socket.end('HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n'); return; }
    const key = createHash('sha1').update(`${incoming.headers['sec-websocket-key']}258EAFA5-E914-47DA-95CA-C5AB0DC85B11`).digest('base64');
    socket.write(`HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ${key}\r\nSec-WebSocket-Protocol: bearer\r\n\r\n`);
    this.socket = socket;
    let received = Buffer.alloc(0);
    socket.on('data', (chunk: Buffer) => {
      received = Buffer.concat([received, chunk]);
      for (let next = readFrame(received); next; next = readFrame(received)) {
        received = received.subarray(next.size);
        if (next.opcode === OPCODE.close) { socket.end(frame(OPCODE.close, next.payload)); return; }
        if (next.opcode !== OPCODE.text) continue;
        const message = JSON.parse(next.payload.toString('utf8')) as ProjectMessage;
        this.messages.push(message);
        this.onMessage(message);
      }
    });
  }
  send(text: string, opcode: 'text' | 'binary' = 'text'): void { this.socket?.write(frame(OPCODE[opcode], Buffer.from(text))); }
  /** 相手から閉じる。 */
  close(code: number): void { this.socket?.end(frame(OPCODE.close, Buffer.from([code >> 8, code & 0xff]))); }
  destroy(): void { this.socket?.destroy(); }
}
