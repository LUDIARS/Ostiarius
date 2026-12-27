// Domain: native-runtime
#include "server/periodic.hpp"

#include <exception>

namespace ostiarius::server {

PeriodicJob::PeriodicJob(std::chrono::milliseconds interval, std::function<void()> job, FirstRun first_run)
    : interval_(interval), job_(std::move(job)), thread_([this, first_run] { run(first_run); }) {}

PeriodicJob::~PeriodicJob() {
    {
        const std::lock_guard lock(mutex_);
        is_stopping_ = true;
    }
    wake_.notify_all();
    thread_.join();
}

void PeriodicJob::run(FirstRun first_run) {
    std::unique_lock lock(mutex_);
    if (first_run == FirstRun::now) run_once(lock);
    while (!wake_.wait_for(lock, interval_, [this] { return is_stopping_; })) run_once(lock);
}

void PeriodicJob::run_once(std::unique_lock<std::mutex>& lock) {
    lock.unlock();
    try {
        job_();
    } catch (const std::exception&) {
        // Node 版の setInterval の仕事はどれも best-effort で、失敗は仕事の中で知らせている。
    }
    lock.lock();
}

} // namespace ostiarius::server
