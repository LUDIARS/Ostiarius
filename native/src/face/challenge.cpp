// Domain: face-verification
#include "face/challenge.hpp"

#include <algorithm>
#include <cmath>

namespace ostiarius::face {

namespace {

constexpr double kBlinkClosed = 0.5;
constexpr double kBlinkOpen = 0.2;
constexpr double kTurnDegrees = 15;
constexpr double kNodDegrees = -12;
constexpr double kFrontDegrees = 5;

double blink_of(const FaceSignals& signals) noexcept { return std::min(signals.eye_blink_left, signals.eye_blink_right); }

} // namespace

std::string_view to_string(ChallengeKind kind) noexcept {
    switch (kind) {
    case ChallengeKind::blink: return "blink";
    case ChallengeKind::turn_left: return "turn_left";
    case ChallengeKind::turn_right: return "turn_right";
    case ChallengeKind::nod: return "nod";
    }
    return "blink";
}

ChallengeKind challenge_from(double unit_random) noexcept {
    constexpr ChallengeKind kKinds[] = {ChallengeKind::blink, ChallengeKind::turn_left, ChallengeKind::turn_right, ChallengeKind::nod};
    return kKinds[std::clamp(static_cast<int>(unit_random * 4), 0, 3)];
}

bool has_moved(ChallengeKind kind, bool already_moved, const FaceSignals& signals) noexcept {
    if (already_moved) return true;
    switch (kind) {
    case ChallengeKind::blink: return blink_of(signals) > kBlinkClosed;
    case ChallengeKind::turn_left: return signals.yaw < -kTurnDegrees;
    case ChallengeKind::turn_right: return signals.yaw > kTurnDegrees;
    case ChallengeKind::nod: return signals.pitch < kNodDegrees;
    }
    return false;
}

bool is_challenge_complete(ChallengeKind kind, bool moved, const FaceSignals& signals) noexcept {
    if (!moved) return false;
    if (kind == ChallengeKind::blink) return blink_of(signals) < kBlinkOpen;
    if (kind == ChallengeKind::nod) return std::abs(signals.pitch) < kFrontDegrees;
    return std::abs(signals.yaw) < kFrontDegrees;
}

} // namespace ostiarius::face
