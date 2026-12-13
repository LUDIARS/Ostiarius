// native/tests/fixtures/attestation.json を Node 版の signAttestation から作り直す。
//   npx tsx scripts/native/make-attestation-fixture.ts
// Ed25519 は決定的なので、同じ鍵と payload なら C++ 版も同じ token を出す (native/tests/attestation_test.cpp)。
// 鍵はテスト専用に毎回生成する使い捨て (本番鍵ではない)。
import { createPrivateKey, createPublicKey, generateKeyPairSync } from 'node:crypto';
import { writeFileSync } from 'node:fs';
import { signAttestation, type SignableAttestation } from '../../server/attestation.ts';

const { privateKey } = generateKeyPairSync('ed25519');
const privateKeyPem = privateKey.export({ type: 'pkcs8', format: 'pem' }).toString();
const key = createPrivateKey(privateKeyPem);
const publicKeyPem = createPublicKey(key).export({ type: 'spki', format: 'pem' }).toString();

const payloads: SignableAttestation[] = [
  {
    sub: 'user-0001', placeId: '0b5f3c1e-6a3d-4c1f-9a3e-2f6b8e1d7c40', lanId: 'lan-test-1',
    nonce: 'q0Zf3xJ8YkWm2Vb7Lr9sTn', issuedAt: 1765584000123, method: 'passkey', assurance: 'medium',
    purpose: 'attendance',
  },
  {
    sub: 'ユーザー\u0007"quote"\\', placeId: '0b5f3c1e-6a3d-4c1f-9a3e-2f6b8e1d7c40', lanId: 'lan-test-1',
    nonce: 'n2', issuedAt: 0, method: 'face', assurance: 'high', purpose: 'mfa',
  },
  {
    sub: null, placeId: '0b5f3c1e-6a3d-4c1f-9a3e-2f6b8e1d7c40', lanId: 'lan-test-1', nonce: 'n3',
    issuedAt: 9007199254740991, method: 'lan', assurance: 'network', purpose: 'registration',
  },
];

const cases = payloads.map((payload) => ({ payload, token: signAttestation(payload, key) }));
writeFileSync(
  new URL('../../native/tests/fixtures/attestation.json', import.meta.url),
  `${JSON.stringify({ privateKeyPem, publicKeyPem, cases }, null, 2)}\n`,
);
console.log(`wrote ${cases.length} cases`);
