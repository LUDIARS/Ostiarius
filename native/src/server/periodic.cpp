#include "server/periodic.hpp"

#include <exception>

namespace ostiarius::server {

PeriodicJob::PeriodicJob(std::chrono::milliseconds interval, std::function<void()> job)
    : interval_(interval), job_(std::move(job)), thread_([this] { run(); }) {}

PeriodicJob::~PeriodicJob() {
    {
        const std::lock_guard lock(mutex_);
        is_stopping_ = true;
    }
    wake_.notify_all();
    thread_.join();
}

void PeriodicJob::run() {
    std::unique_lock lock(mutex_);
    while (!wake_.wait_for(lock, interval_, [this] { return is_stopping_; })) {
        lock.unlock();
        try {
            job_();
        } catch (const std::exception&) {
            // Node 版の setInterval の仕事はどれも best-effort で、失敗は仕事の中で知らせている。
        }
        lock.lock();
    }
}

} // namespace ostiarius::server
