// Domain: face-verification
#pragma once
// server/face/challenge.ts の移植。写真や動画の提示を見分けるための動作の指示と、その進み具合の判定。

#include <functional>
#include <string_view>

namespace ostiarius::face {

enum class ChallengeKind { blink, turn_left, turn_right, nod };
std::string_view to_string(ChallengeKind kind) noexcept;

/** sidecar が返す顔の動き。返さなかった値は 0。角度は度。 */
struct FaceSignals {
    double eye_blink_left = 0;
    double eye_blink_right = 0;
    double yaw = 0;
    double pitch = 0;
};

/** 0 以上 1 未満の値から 1 つ選ぶ。 */
ChallengeKind challenge_from(double unit_random) noexcept;

/** 指示した動きを始めたか (1 度でも超えれば以後は true)。 */
bool has_moved(ChallengeKind kind, bool already_moved, const FaceSignals& signals) noexcept;
/** 動いた後に正面へ戻ったか。 */
bool is_challenge_complete(ChallengeKind kind, bool moved, const FaceSignals& signals) noexcept;

} // namespace ostiarius::face
