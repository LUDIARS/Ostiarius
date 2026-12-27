// Domain: native-runtime
#pragma once
// 止める合図で打ち切れる待ち (setTimeout の代わりに、専用のスレッドで使う)。

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stop_token>

namespace ostiarius::server {

/** duration だけ待つ。途中で止める合図が来たらすぐ false。 */
inline bool wait_unless_stopped(const std::stop_token& stop, std::chrono::milliseconds duration) {
    std::mutex mutex;
    std::condition_variable_any wake;
    std::unique_lock lock(mutex);
    wake.wait_for(lock, stop, duration, [] { return false; });
    return !stop.stop_requested();
}

} // namespace ostiarius::server
