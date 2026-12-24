// Domain: native-runtime
#pragma once
// setInterval の代わり。専用のスレッドで一定の間隔ごとに仕事をする (重ならない。前の回が長引けば次は遅れる)。

#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

namespace ostiarius::server {

// Thread-safety: thread-compatible。job は専用のスレッドで 1 回ずつ動き、破棄は動いている回が終わるまで待つ (job の中から破棄しない)。
class PeriodicJob {
public:
    enum class FirstRun { after_interval, now };
    /** job は例外を投げてもよい (捨てて次の回へ進む)。 */
    PeriodicJob(std::chrono::milliseconds interval, std::function<void()> job, FirstRun first_run = FirstRun::after_interval);
    /** 待ちを打ち切り、動いている回の終わりを待つ。 */
    ~PeriodicJob();
    PeriodicJob(const PeriodicJob&) = delete;
    PeriodicJob& operator=(const PeriodicJob&) = delete;

private:
    void run(FirstRun first_run);
    void run_once(std::unique_lock<std::mutex>& lock);

    std::chrono::milliseconds interval_;
    std::function<void()> job_;
    std::mutex mutex_;
    std::condition_variable wake_;
    bool is_stopping_ = false;
    std::thread thread_;
};

} // namespace ostiarius::server
