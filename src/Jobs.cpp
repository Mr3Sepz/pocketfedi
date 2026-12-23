#include "Jobs.h"

#include <chrono>
#include <cstdio>
#include <exception>

Jobs::Jobs(int imageThreads) {
    img_.lifo = true;
    for (int i = 0; i < imageThreads; ++i) threads_.emplace_back([this] { worker(img_); });
}

Jobs::~Jobs() { stop(); }

void Jobs::stop() {
    if (stop_.exchange(true)) return;
    {
        std::lock_guard<std::mutex> lock(apiM_);
        for (auto& q : api_) q.second->cv.notify_all();
    }
    img_.cv.notify_all();
    for (std::thread& t : threads_) t.join();
    threads_.clear();
}

void Jobs::worker(Queue& q) {
    for (;;) {
        std::function<void()> fn;
        {
            std::unique_lock<std::mutex> lock(q.m);
            // (timeout: a stop signal between check and wait is not lost)
            while (!stop_ && q.q.empty()) q.cv.wait_for(lock, std::chrono::milliseconds(500));
            if (stop_) return;
            if (q.lifo) {
                fn = std::move(q.q.back());
                q.q.pop_back();
            } else {
                fn = std::move(q.q.front());
                q.q.pop_front();
            }
            ++running_;
        }
        try {
            fn();
        } catch (const std::exception& e) {
            std::fprintf(stderr, "job: %s\n", e.what());
        }
        --running_;
    }
}

void Jobs::api(int lane, std::function<void()> fn) {
    std::lock_guard<std::mutex> l(apiM_);
    if (stop_) return;
    auto& q = api_[lane];
    if (!q) {
        q = std::make_unique<Queue>();
        Queue* raw = q.get();
        threads_.emplace_back([this, raw] { worker(*raw); });
    }
    {
        std::lock_guard<std::mutex> lock(q->m);
        q->q.push_back(std::move(fn));
    }
    q->cv.notify_one();
}

void Jobs::image(std::function<void()> fn) {
    {
        std::lock_guard<std::mutex> lock(img_.m);
        img_.q.push_back(std::move(fn));
    }
    img_.cv.notify_one();
}

void Jobs::runOnMain(std::function<void()> fn) {
    std::lock_guard<std::mutex> lock(mainM_);
    main_.push_back(std::move(fn));
}

int Jobs::pumpMain(int max) {
    int n = 0;
    while (n < max) {
        std::function<void()> fn;
        {
            std::lock_guard<std::mutex> lock(mainM_);
            if (main_.empty()) break;
            fn = std::move(main_.front());
            main_.pop_front();
        }
        fn();
        ++n;
    }
    return n;
}

bool Jobs::idle() const {
    auto& self = const_cast<Jobs&>(*this);
    std::lock_guard<std::mutex> l(self.apiM_);
    for (auto& q : self.api_) {
        std::lock_guard<std::mutex> a(q.second->m);
        if (!q.second->q.empty()) return false;
    }
    std::lock_guard<std::mutex> b(self.img_.m);
    std::lock_guard<std::mutex> c(self.mainM_);
    return img_.q.empty() && main_.empty() && running_ == 0;
}
