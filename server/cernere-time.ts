// Domain: face-verification
// Cernere が返す時刻を epoch ms にする。Cernere は ISO 8601 の文字列で返す (数もそのまま受ける)。
// 地方時に読まれる形 (オフセットの無い日時) は受けない。native/src/face/local_store.cpp の cernere_time と同じ。

const ISO_WITH_OFFSET = /^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}(?::\d{2}(?:\.\d+)?)?(?:Z|[+-]\d{2}:\d{2})$/;
/** Date が表せる端。 */
export const MAX_TIME_MS = 8.64e15;

/** 時刻として読めなければ null。 */
export function cernereTime(value: unknown): number | null {
  const ms = typeof value === 'string' && ISO_WITH_OFFSET.test(value) ? Date.parse(value) : value;
  return typeof ms === 'number' && Number.isFinite(ms) && Math.abs(ms) <= MAX_TIME_MS ? Math.trunc(ms) : null;
}
