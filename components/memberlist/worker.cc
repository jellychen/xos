/**
 * @file worker.cc
 * @brief Drives asynchronous I/O for registered nodes on one worker per process.
 */

#include "worker.h"
#include "engine.h"
#include "backend/worker-io.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <thread>

namespace XOS::Memberlist::Detail {

#if !defined(__EMSCRIPTEN__) && !defined(__wasi__)

using namespace std::chrono_literals;

/**
 * @brief Owns the worker and protects engine lifetimes during each poll cycle.
 */
class Worker final {
public:

    /**
     * @brief Allocates the native notification endpoint on first worker use.
     */
    Worker() {
        std::error_code error;
        signal_ = CreateNativeTransport(Address::Parse("127.0.0.1", 0), {}, 1s, error);
        if (!signal_) {
            signal_ = CreateNativeTransport(Address::Parse("::1", 0), {}, 1s, error);
        }
    }

    /**
     * @brief Wakes and joins the process worker before closing its notification endpoint.
     */
    ~Worker() {
        {
            std::scoped_lock lock(mutex_);
            stopping_ = true;
        }
        Wake();
        if (thread_.joinable()) {
            thread_.join();
        }
    }

    /**
     * @brief Registers an engine under the same lock used during its poll.
     * @param engine Engine to register.
     * @return Startup error or success.
     */
    std::error_code Attach(Engine& engine) {
        {
            std::scoped_lock lock(mutex_);
            if (!thread_.joinable()) {
                try {
                    thread_ = std::thread([this] { Run(); });
                } catch (const std::system_error& error) {
                    return error.code();
                }
            }
            if (std::ranges::find(engines_, &engine) == engines_.end()) {
                engines_.push_back(&engine);
                std::scoped_lock engineLock(engine.mutex_);
                engine.attached_ = true;
            }
        }
        Wake();
        return {};
    }

    /**
     * @brief Removes an engine after any in-progress poll has finished.
     * @param engine Engine being shut down.
     */
    void Detach(Engine& engine) {
        {
            std::scoped_lock lock(mutex_);
            std::erase(engines_, &engine);
        }
        Wake();
    }

    /**
     * @brief Signals newly queued work without taking the registration lock.
     */
    void Wake() noexcept {
        generation_.fetch_add(1, std::memory_order_release);
        if (signal_) {
            signal_->Wake();
        }
        pending_.notify_one();
    }

private:

    /**
     * @brief Polls engines and waits on a combined native readiness set.
     */
    void Run() {
        // Socket handles remain valid throughout the wait even when a node unregisters.
        std::vector<std::shared_ptr<Transport>> pins;
        std::vector<WaitHandle>                 handles;
        while (true) {
            pins.clear();
            handles.clear();
            auto       delay    = 1000ms;
            const auto observed = generation_.load(std::memory_order_acquire);
            {
                std::unique_lock lock(mutex_);
                if (stopping_) {
                    return;
                }
                if (engines_.empty()) {
                    pending_.wait(lock, [&] { return stopping_ || !engines_.empty(); });
                    continue;
                }
                if (signal_) {
                    static_cast<void>(signal_->Poll(Clock::now()));
                    CollectWaitHandles(*signal_, handles);
                }
                for (auto* engine : engines_) {
                    std::scoped_lock engineLock(engine->mutex_);
                    engine->Tick(Clock::now());
                    delay = std::min(delay, engine->NextDelay(Clock::now()));
                    if (signal_ && CollectWaitHandles(*engine->transport_, handles)) {
                        pins.push_back(engine->transport_);
                    } else {
                        // Host adapters can be used with the common worker even without native FDs.
                        delay = std::min(delay, 2ms);
                    }
                }

                if (!signal_) {
                    pending_.wait_for(lock, delay, [&] {
                        return stopping_ || generation_.load(std::memory_order_acquire) != observed;
                    });
                    continue;
                }
            }
            // If a node registered during preparation, rebuild its descriptors immediately.
            if (generation_.load(std::memory_order_acquire) == observed) {
                WaitForNetwork(handles, delay);
            }
        }
    }

    /**
     * @brief Registry, wake condition and node pointers valid under the registry lock.
     */
    std::mutex              mutex_;
    std::condition_variable pending_;
    std::vector<Engine*>    engines_;

    /**
     * @brief Worker and its system notification transport.
     */
    std::thread                thread_;
    std::unique_ptr<Transport> signal_;

    /**
     * @brief Wake generation and stop state.
     */
    std::atomic<std::uint64_t> generation_{0};
    bool                       stopping_ = false;
};

/**
 * @brief Returns a reference-counted worker that can outlive the process's static reference.
 * @return Shared worker instance.
 */
std::shared_ptr<Worker> SharedWorker() {
    static const auto worker = std::make_shared<Worker>();
    return worker;
}

#endif

/**
 * @brief Enables shared background I/O for one engine.
 * @param engine Configured node to register.
 * @return Startup status or platform capability error.
 */
std::error_code AttachWorker(Engine& engine) {
#if defined(__EMSCRIPTEN__) || defined(__wasi__)
    static_cast<void>(engine);
    return std::make_error_code(std::errc::operation_not_supported);
#else
    auto       worker = SharedWorker();
    const auto error  = worker->Attach(engine);
    if (!error) {
        std::scoped_lock lock(engine.mutex_);
        engine.worker_handle_ = std::move(worker);
    }
    return error;
#endif
}

/**
 * @brief Removes one engine before it stops its transport.
 * @param engine Node removed from the shared registry.
 */
void DetachWorker(Engine& engine) {
#if defined(__EMSCRIPTEN__) || defined(__wasi__)
    static_cast<void>(engine);
#else
    engine.worker_handle_->Detach(engine);
#endif
}

/**
 * @brief Notifies the existing worker of new local work while the engine lock is held.
 * @param engine Engine with a possible registration.
 */
void NotifyWorker(const Engine& engine) noexcept {
#if defined(__EMSCRIPTEN__) || defined(__wasi__)
    static_cast<void>(engine);
#else
    if (engine.worker_handle_) {
        engine.worker_handle_->Wake();
    }
#endif
}

}
