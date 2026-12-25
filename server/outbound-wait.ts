// Domain: gateway-bootstrap
// 外のサービスを一回呼ぶときに待つ上限。native/src/server/fetch.hpp と同じ値。

/** 画面や呼び出し元が待っている間の呼び出し。 */
export const SCREEN_TIMEOUT_MS = 8_000;
/** 裏で動く同期と再送の呼び出し。 */
export const SYNC_TIMEOUT_MS = 15_000;
/** 死活の口からの呼び出し。 */
export const HEALTH_TIMEOUT_MS = 1_000;
