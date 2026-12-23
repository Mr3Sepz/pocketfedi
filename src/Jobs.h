// Worker threads. API jobs run in order on one thread per account (sources keep state);
// image jobs run newest-first on several threads (what was just scrolled
// into view loads first). Results come back via runOnMain().
#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

class Jobs {
public:
    Jobs(int imageThreads);
    ~Jobs();

    // lane: index of the account; jobs of one lane run in order on one thread.
    void api(int lane, std::function<void()> fn);
    void image(std::function<void()> fn);
    void runOnMain(std::function<void()> fn);
    // Executes queued main-thread callbacks; returns how many ran.
    int pumpMain(int max = 64);
    bool idle() const; // nothing queued or running anywhere
    void stop();

private:
    struct Queue {
        std::mutex m;
        std::condition_variable cv;
        std::deque<std::function<void()>> q;
        bool lifo = false;
    };
    void worker(Queue& q);

    std::map<int, std::unique_ptr<Queue>> api_;
    std::mutex apiM_;
    Queue img_;
    std::mutex mainM_;
    std::deque<std::function<void()>> main_;
    std::vector<std::thread> threads_;
    std::atomic<bool> stop_{false};
    std::atomic<int> running_{0};
};
