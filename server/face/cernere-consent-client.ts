// Cernere の **同意記録** の HTTP 接点。
//
// 2026-09-12 (spec/plan/face-data-local-only.md §2): 顔テンプレート・顔写真は Cernere に
// 置かないので、`PUT /api/identity/face-template` は廃止した。Cernere に残る顔まわりの
// 書き込みは「同意の記録」と「同意の撤回」だけで、どちらも生体情報を運ばない。
//
// 契約 (spec/interface/cernere-face-template.md §A):
//   - GET  /api/identity/face-consent/policy -> { version, text }  ※認証なし
//   - POST /api/identity/face-consent        -> { consentId, at }  ※生徒本人 token
//   - POST /api/identity/face-consent/revoke -> 204/200            ※service token
//
// 同意は本人しか記録できない (Cernere は authHeader の sub を同意者にする)。
// kiosk は生徒の authCode を `POST /api/auth/code/exchange` で交換した短命
// accessToken を渡す。service token では 401 になる。

import type { ServiceTokenProvider } from '../cernere-service-token.ts';
import { cernereTime } from '../cernere-time.ts';
import { SCREEN_TIMEOUT_MS, SYNC_TIMEOUT_MS } from '../outbound-wait.ts';

export interface CernereConsentClientOptions {
  baseUrl: string;
  serviceToken: ServiceTokenProvider;
  facilityId: string;
}

/** Cernere が配る、いまの同意の版と文面。 */
export interface ConsentPolicy {
  version: string;
  text: string;
}

export interface RecordedConsent {
  consentId: string;
  /** 生徒に示した版。 */
  policyVersion: string;
  at: number;
}

export interface ConsentAnswer {
  /** 記録できなければ null。 */
  recorded: RecordedConsent | null;
  /** 示した版がもう今の版ではない (409)。新しい文面を示し直す。 */
  policyOutdated: boolean;
}

const NOT_RECORDED: ConsentAnswer = { recorded: null, policyOutdated: false };

export interface RevokeConsentInput {
  userId: string;
  /** 立ち会った職員 (Cernere 側の audit に残る)。 */
  revokedBy: string;
}

/**
 * 同意の記録・撤回だけを担う Cernere クライアント (生体情報は運ばない)。
 *
 * @implements spec/plan/biometric-data-policy.md#4-同意
 */
export class CernereConsentClient {
  /** @implements spec/plan/biometric-data-policy.md#4-同意 */
  constructor(private readonly options: CernereConsentClientOptions) {}

  /**
   * 生徒に示す版と文面を取る。取れなければ null (同意を求めずに登録を始めない)。
   *
   * @implements spec/plan/biometric-data-policy.md#4-同意
   */
  async fetchPolicy(): Promise<ConsentPolicy | null> {
    try {
      const response = await fetch(`${this.options.baseUrl}/api/identity/face-consent/policy`, { signal: AbortSignal.timeout(SCREEN_TIMEOUT_MS) });
      if (!response.ok) return null;
      const body = await response.json() as { version?: unknown; text?: unknown } | null;
      if (typeof body?.version !== 'string' || !body.version || typeof body.text !== 'string' || !body.text) return null;
      return { version: body.version, text: body.text };
    } catch {
      return null;
    }
  }

  /**
   * 生徒に示した版そのもので同意を記録する。
   *
   * @implements spec/plan/biometric-data-policy.md#4-同意
   */
  async recordConsent(studentAccessToken: string, policyVersion: string): Promise<ConsentAnswer> {
    try {
      const response = await fetch(`${this.options.baseUrl}/api/identity/face-consent`, {
        signal: AbortSignal.timeout(SCREEN_TIMEOUT_MS),
        method: 'POST',
        headers: { authorization: `Bearer ${studentAccessToken}`, 'content-type': 'application/json' },
        body: JSON.stringify({ policyVersion, facilityId: this.options.facilityId }),
      });
      if (response.status === 409) return { recorded: null, policyOutdated: true };
      if (!response.ok) return NOT_RECORDED;
      const body = await response.json() as { consentId?: unknown; at?: unknown } | null;
      if (typeof body?.consentId !== 'string') return NOT_RECORDED;
      return { recorded: { consentId: body.consentId, policyVersion, at: cernereTime(body.at) ?? Date.now() }, policyOutdated: false };
    } catch {
      return NOT_RECORDED;
    }
  }

  /**
   * kiosk 上で本人が (職員立会いで) 登録を消したことを Cernere の同意へ反映する。
   * ローカル削除は先に完了させ、この呼び出しは outbox で再送する。
   */
  async revokeConsent(input: RevokeConsentInput): Promise<boolean> {
    try {
      const response = await fetch(`${this.options.baseUrl}/api/identity/face-consent/revoke`, {
        signal: AbortSignal.timeout(SYNC_TIMEOUT_MS),
        method: 'POST',
        headers: { authorization: `Bearer ${await this.options.serviceToken()}`, 'content-type': 'application/json' },
        body: JSON.stringify({
          userId: input.userId,
          facilityId: this.options.facilityId,
          revokedBy: input.revokedBy,
        }),
      });
      return response.ok;
    } catch {
      return false;
    }
  }
}
