/**
 * @file io-reactor.cc
 * @brief Shared nonblocking reactor for coroutine-based protocol clients.
 */

#include "io-task.h"
#include "callback-pool.h"
#include "error.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

namespace Net::Detail {

#ifdef NXR_NET_SSH_ENABLED
/**
 * @brief Initialize the libssh2 runtime before starting workers that may use it.
 */
void InitializeSshRuntime();
#endif

namespace {

using Clock = IoState::Clock;
using namespace std::chrono_literals;

/**
 * @brief Admission limit per poller, including its inbox and active transfers.
 */
constexpr std::size_t kLimit = 1024;

/**
 * @brief Polls many protocol operations on a single I/O thread.
 */
class IoReactor final {
public:

    /**
     * @brief Allocate the poller and its bounded work buffers before starting the thread.
     */
    IoReactor() : multi_(curl_multi_init(), curl_multi_cleanup) {
        if (!multi_) {
            CheckCurl(CURLE_FAILED_INIT);
        }
        CheckMulti(curl_multi_setopt(multi_.get(), CURLMOPT_MAXCONNECTS, 32L));
        pending_.reserve(kLimit);
        active_.reserve(kLimit);
        sockets_.reserve(kLimit);
        owners_.reserve(kLimit);
        worker_ = std::thread([this] { Run(); });
    }

    /**
     * @brief Wake the poller and release its thread before destroying the Multi handle.
     */
    ~IoReactor() {
        {
            std::lock_guard lock(mutex_);
            stopping_ = true;
        }
        curl_multi_wakeup(multi_.get());
        worker_.join();
    }

    /**
     * @brief Accept an operation and wake the poller.
     * @param state Frame-owned state registered by the caller.
     * @return True when admitted, false when this worker is at capacity.
     * @throws Error If the poller is no longer accepting work.
     */
    bool TryAdd(IoState& state) {
        {
            std::lock_guard lock(mutex_);
            if (failure_) {
                std::rethrow_exception(failure_);
            }
            if (stopping_) {
                throw Error(ErrorKind::CANCELLED, "Network reactor stopped");
            }
            if (outstanding_ == kLimit) {
                return false;
            }
            if (state.stop_.stop_possible()) {
                state.cancel_wakeup_.emplace(state.stop_, [this]() noexcept { WakeForSignal(); });
            }
            pending_.push_back(&state);
            ++outstanding_;
        }
        curl_multi_wakeup(multi_.get());
        return true;
    }

private:

    /**
     * @brief Wake the poller when a stop request or callback completion needs attention.
     */
    void WakeForSignal() noexcept {
        if (!signal_pending_.exchange(true, std::memory_order_acq_rel)) {
            curl_multi_wakeup(multi_.get());
        }
    }

    /**
     * @brief Remove the current libcurl handle before the coroutine can release it.
     * @param state Operation owning the attached transfer.
     */
    void Detach(IoState& state) noexcept {
        if (auto* handle = std::exchange(state.attached_, nullptr)) {
            curl_multi_remove_handle(multi_.get(), handle);
        }
    }

    /**
     * @brief Detach resources and complete the future on success, cancellation or failure.
     * @param state Operation to retire.
     * @param failure Optional reactor-level error.
     */
    void Complete(IoState& state, std::exception_ptr failure = {}) noexcept {
        Detach(state);
        {
            std::lock_guard lock(mutex_);
            --outstanding_;
        }
        state.finish_(state, std::move(failure));
    }

    /**
     * @brief Lift completed libcurl transfers into ready coroutine continuations.
     */
    void Collect() {
        int count = 0;
        while (auto* message = curl_multi_info_read(multi_.get(), &count)) {
            if (message->msg != CURLMSG_DONE) {
                continue;
            }
            char* user = nullptr;
            CheckCurl(curl_easy_getinfo(message->easy_handle, CURLINFO_PRIVATE, &user));
            auto& state   = *reinterpret_cast<IoState*>(user);
            state.result_ = message->data.result;
            if (!state.retained_ || state.result_ != CURLE_OK) {
                Detach(state);
            }
            state.ready_ = true;
        }
    }

    /**
     * @brief Resume a ready operation and register its next libcurl request.
     * @param state Operation ready to resume.
     * @return True once it has completed and the frame was released.
     */
    bool Step(IoState& state) {
        try {
            const auto now = Clock::now();
            if (!state.callback_done_.stop_possible() &&
                (state.stop_.stop_requested() || now >= state.deadline_)) {
                const auto kind =
                    state.stop_.stop_requested() ? ErrorKind::CANCELLED : ErrorKind::TIMEOUT;
                auto failure = std::make_exception_ptr(Error(
                    kind,
                    kind == ErrorKind::CANCELLED ? "Network operation cancelled"
                                                 : "Network operation timed out"));
                if (!state.started_) {
                    Complete(state, std::move(failure));
                    return true;
                }
                if (!state.retained_) {
                    Detach(state);
                }
                state.failure_ = std::move(failure);
                state.ready_   = true;
            }
            if (!state.ready_ && now < state.wake_ && !state.callback_done_.stop_requested()) {
                return false;
            }

            state.ready_ = false;
            state.callback_wakeup_.reset();
            if (state.progress_ && !state.failure_ && !state.progress_(state, state.context_)) {
                return false;
            }
            state.started_ = true;
            state.frame_.resume();
            if (state.frame_.done()) {
                Complete(state);
                return true;
            }

            if (auto* easy = std::exchange(state.submit_, nullptr)) {
                SetOption(easy, CURLOPT_PRIVATE, &state);
                CheckMulti(curl_multi_add_handle(multi_.get(), easy));
                state.attached_ = easy;
            }
            if (state.callback_done_.stop_possible()) {
                state.callback_wakeup_.emplace(
                    state.callback_done_, [this]() noexcept { WakeForSignal(); });
            }
            return false;
        } catch (...) {
            Complete(state, std::current_exception());
            return true;
        }
    }

    /**
     * @brief Gather readiness interests and wait without blocking individual network tasks.
     */
    void Poll() {
        const auto now  = Clock::now();
        auto       wake = now + 1000ms;
        sockets_.clear();
        owners_.clear();
        for (auto* state : active_) {
            if (!state->callback_done_.stop_possible()) {
                wake = std::min(wake, state->deadline_);
            }
            wake = std::min(wake, state->wake_);
            if (state->socket_.fd != CURL_SOCKET_BAD) {
                sockets_.push_back(state->socket_);
                owners_.push_back(state);
            }
        }

        const auto interval = std::max(0ms, std::chrono::ceil<std::chrono::milliseconds>(wake - now));
        CheckMulti(curl_multi_poll(
            multi_.get(),
            sockets_.data(),
            static_cast<unsigned int>(sockets_.size()),
            static_cast<int>(interval.count()),
            nullptr));
        for (std::size_t i = 0; i < sockets_.size(); ++i) {
            if (sockets_[i].revents != 0) {
                auto& state   = *owners_[i];
                state.events_ = sockets_[i].revents;
                state.ready_  = true;
            }
        }
    }

    /**
     * @brief Poll active transfers, admit work and shut down every accepted frame on failure.
     */
    void Run() noexcept {
        try {
            ConfigureWorkerSignals();
            for (;;) {
                signal_pending_.exchange(false, std::memory_order_acq_rel);
                {
                    std::lock_guard lock(mutex_);
                    active_.insert(active_.end(), pending_.begin(), pending_.end());
                    pending_.clear();
                    if (stopping_) {
                        break;
                    }
                }

                // Newly added easy handles must get a perform pass before the next poll.
                std::erase_if(active_, [this](IoState* state) { return Step(*state); });
                int running = 0;
                CheckMulti(curl_multi_perform(multi_.get(), &running));
                Collect();
                if (std::none_of(active_.begin(), active_.end(),
                                 [](const IoState* state) { return state->ready_; })) {
                    Poll();
                }
            }
            FailAll(
                std::make_exception_ptr(Error(ErrorKind::CANCELLED, "Network reactor stopped")));
        } catch (...) {
            FailAll(std::current_exception());
        }
    }

    /**
     * @brief Fail queued and active operations after a worker-level error.
     * @param failure Reason the worker stopped.
     */
    void FailAll(std::exception_ptr failure) noexcept {
        {
            std::lock_guard lock(mutex_);
            failure_ = failure;
            active_.insert(active_.end(), pending_.begin(), pending_.end());
            pending_.clear();
        }
        for (auto* state : active_) {
            Complete(*state, failure);
        }
        active_.clear();
    }

    /**
     * @brief libcurl connection cache and its associated poller.
     */
    MultiHandle multi_;

    /**
     * @brief Coalesce signal wakeups until the worker checks its operations again.
     */
    std::atomic<bool> signal_pending_ = false;

    /**
     * @brief Incoming and active non-owning frame queues.
     */
    std::vector<IoState*> pending_, active_;

    /**
     * @brief Native readiness buffers rebuilt before each poll.
     */
    std::vector<curl_waitfd> sockets_;
    std::vector<IoState*>    owners_;

    /**
     * @brief Synchronizes admission, completion accounting and shutdown.
     */
    std::mutex         mutex_;
    std::size_t        outstanding_ = 0;
    bool               stopping_    = false;
    std::exception_ptr failure_;

    /**
     * @brief Sole worker for this poller.
     */
    std::thread worker_;
};

}  // namespace

/**
 * @brief Select one shared protocol poller and submit an operation.
 * @param state Frame-owned operation state.
 * @throws Error If the selected poller cannot accept additional work.
 */
void SubmitIo(IoState& state) {
    RequireAsyncDns();
#ifdef NXR_NET_SSH_ENABLED
    InitializeSshRuntime();
#endif
#ifdef NXR_NET_CAPTURE_ENABLED
    CallbackPool::Capture();
#endif
    CallbackPool::Operations();
    static std::array<IoReactor, 4> reactors;
    static std::atomic<std::size_t> next = 0;
    if (state.affinity_ == IoAffinity::SINGLE_SHARD) {
        if (reactors.front().TryAdd(state)) {
            return;
        }
    } else {
        const auto first = next.fetch_add(1, std::memory_order_relaxed) % reactors.size();
        for (std::size_t offset = 0; offset < reactors.size(); ++offset) {
            if (reactors[(first + offset) % reactors.size()].TryAdd(state)) {
                return;
            }
        }
    }
    throw Error(ErrorKind::BACKPRESSURE, "Network reactor admission limit reached");
}

}  // namespace Net::Detail
