// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <pthread.h>

#include <cstddef>

// std::thread offers no way to choose the stack size (128 KB on Switch) and, without exceptions,
// ends the whole program when a thread cannot be created. This one does neither.
class WorkerThread {
public:
    WorkerThread() = default;
    WorkerThread(const WorkerThread&) = delete;
    WorkerThread& operator=(const WorkerThread&) = delete;

    bool joinable() const { return running_; }

    // Runs (self->*Main)() on its own thread. False if the system has no thread or memory left.
    template <auto Main, class T>
    bool start(T* self) {
        if (running_) return true;
        pthread_attr_t attr;
        if (pthread_attr_init(&attr) != 0) return false;
        pthread_attr_setstacksize(&attr, kStackBytes);
        running_ = pthread_create(&id_, &attr, [](void* p) -> void* {
            (static_cast<T*>(p)->*Main)();
            return nullptr;
        }, self) == 0;
        pthread_attr_destroy(&attr);
        return running_;
    }

    void join() {
        if (!running_) return;
        pthread_join(id_, nullptr);
        running_ = false;
    }

private:
    static constexpr size_t kStackBytes = 512 * 1024; // must stay a multiple of 4 KB

    pthread_t id_{};
    bool running_ = false;
};
