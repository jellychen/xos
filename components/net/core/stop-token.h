/**
 * @file stop-token.h
 * @brief Cooperative cancellation for Net, including SDKs without C++20 stop tokens.
 */

#ifndef NXR_NET_CORE_STOP_TOKEN_H
#define NXR_NET_CORE_STOP_TOKEN_H

#include <version>

// Some libc++ SDKs ship the header while leaving the stop-token declarations disabled.
#if defined(__cpp_lib_jthread) && __has_include(<stop_token>) && !defined(NXR_NET_PORTABLE_STOP_TOKEN)

#include <stop_token>

namespace Net {

using StopToken  = std::stop_token;
using StopSource = std::stop_source;
template <typename Callback>
using StopCallback                = std::stop_callback<Callback>;
inline constexpr auto NoStopState = std::nostopstate;

}  // namespace Net

#else

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

namespace Net {
namespace Detail {

struct StopRegistration {
    using List = std::list<std::shared_ptr<StopRegistration>>;

    virtual ~StopRegistration()    = default;
    virtual void Invoke() noexcept = 0;

    std::optional<List::iterator> position;
    std::thread::id               caller;
};

struct StopState {
    std::mutex               mutex;
    std::condition_variable  finished;
    StopRegistration::List   callbacks;
    std::atomic<std::size_t> sources{1};
    std::atomic<bool>        stopped{false};
};

}  // namespace Detail

/** @brief Observes cancellation without owning the ability to request it. */
class StopToken final {
public:

    StopToken() noexcept = default;

    [[nodiscard]] bool stop_requested() const noexcept {
        return state_ && state_->stopped.load(std::memory_order_acquire);
    }

    [[nodiscard]] bool stop_possible() const noexcept {
        return state_ && (state_->sources.load(std::memory_order_acquire) != 0 || stop_requested());
    }

    friend bool operator==(const StopToken&, const StopToken&) noexcept = default;

private:

    friend class StopSource;
    template <typename>
    friend class StopCallback;

    explicit StopToken(const std::shared_ptr<Detail::StopState>& state) noexcept : state_(state) {
    }

    std::shared_ptr<Detail::StopState> state_;
};

struct NoStopStateTag {};

inline constexpr NoStopStateTag NoStopState;

/** @brief Shares the ability to request cancellation with copies of this source. */
class StopSource final {
public:

    StopSource() : state_(std::make_shared<Detail::StopState>()) {
    }

    explicit StopSource(NoStopStateTag) noexcept {
    }

    StopSource(StopSource&&) noexcept = default;

    StopSource(const StopSource& other) noexcept : state_(other.state_) {
        if (state_) {
            state_->sources.fetch_add(1, std::memory_order_relaxed);
        }
    }

    StopSource& operator=(StopSource other) noexcept {
        state_.swap(other.state_);
        return *this;
    }

    ~StopSource() {
        if (state_) {
            state_->sources.fetch_sub(1, std::memory_order_release);
        }
    }

    [[nodiscard]] StopToken get_token() const noexcept {
        return StopToken(state_);
    }

    [[nodiscard]] bool stop_possible() const noexcept {
        return static_cast<bool>(state_);
    }

    [[nodiscard]] bool stop_requested() const noexcept {
        return get_token().stop_requested();
    }

    friend bool operator==(const StopSource&, const StopSource&) noexcept = default;

    bool request_stop() const noexcept {
        const auto state = state_;
        if (!state) {
            return false;
        }
        std::unique_lock lock(state->mutex);
        if (state->stopped.exchange(true, std::memory_order_acq_rel)) {
            return false;
        }
        while (!state->callbacks.empty()) {
            auto callback = std::move(state->callbacks.front());
            state->callbacks.pop_front();
            callback->position.reset();
            callback->caller = std::this_thread::get_id();
            lock.unlock();
            // The local owner keeps the callable alive if it destroys its own registration.
            callback->Invoke();
            lock.lock();
            callback->caller = {};
            state->finished.notify_all();
            lock.unlock();
            callback.reset();
            lock.lock();
        }
        return true;
    }

private:

    std::shared_ptr<Detail::StopState> state_;
};

/** @brief Deregisters on destruction, waiting only for a callback on a different thread. */
template <typename Callback>
class StopCallback final {
public:

    template <typename Function>
    explicit StopCallback(const StopToken& token, Function&& function)
        : state_(token.state_),
          callback_(std::make_shared<Registration>(std::forward<Function>(function))) {
        if (!token.stop_possible()) {
            return;
        }
        std::unique_lock lock(state_->mutex);
        if (token.stop_requested()) {
            lock.unlock();
            callback_->Invoke();
        } else if (token.stop_possible()) {
            callback_->position = state_->callbacks.insert(state_->callbacks.begin(), callback_);
        }
    }

    StopCallback(const StopCallback&)            = delete;
    StopCallback& operator=(const StopCallback&) = delete;

    ~StopCallback() {
        if (!state_) {
            return;
        }
        std::unique_lock lock(state_->mutex);
        if (callback_->position) {
            state_->callbacks.erase(*callback_->position);
        } else {
            const auto self = std::this_thread::get_id();
            state_->finished.wait(lock, [&] {
                return callback_->caller == std::thread::id{} || callback_->caller == self;
            });
        }
    }

private:

    struct Registration final : Detail::StopRegistration {
        template <typename Function>
        explicit Registration(Function&& function) : callback(std::forward<Function>(function)) {
        }

        void Invoke() noexcept override {
            std::move(callback)();
        }

        Callback callback;
    };

    std::shared_ptr<Detail::StopState> state_;
    std::shared_ptr<Registration>      callback_;
};

}  // namespace Net

#endif
#endif  // NXR_NET_CORE_STOP_TOKEN_H
