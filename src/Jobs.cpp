#include "Jobs.h"

Jobs::Jobs(int imageThreads) {
    img_.lifo = true;
    threads_.emplace_back([this] { worker(api_); });
    for (int i = 0; i < imageThreads; ++i) threads_.emplace_back([this] { worker(img_); });
}

Jobs::~Jobs() { stop(); }

void Jobs::stop() {
    if (stop_.exchange(true)) return;
    api_.cv.notify_all();
    img_.cv.notify_all();
    for (std::thread& t : threads_) t.join();
    threads_.clear();
}

void Jobs::worker(Queue& q) {
    for (;;) {
        std::function<void()> fn;
        {
            std::unique_lock<std::mutex> lock(q.m);
            q.cv.wait(lock, [&] { return stop_ || !q.q.empty(); });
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
        fn();
        --running_;
    }
}

void Jobs::api(std::function<void()> fn) {
    {
        std::lock_guard<std::mutex> lock(api_.m);
        api_.q.push_back(std::move(fn));
    }
    api_.cv.notify_one();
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
    std::lock_guard<std::mutex> a(self.api_.m);
    std::lock_guard<std::mutex> b(self.img_.m);
    std::lock_guard<std::mutex> c(self.mainM_);
    return api_.q.empty() && img_.q.empty() && main_.empty() && running_ == 0;
}
