/**
 * @file text-server.cc
 * @brief Owns the callback listener's transport loop and bounded shutdown coordination.
 */

#include "text-server.h"

#include "backend/target.h"

#include <utility>

#if defined(XOS_IPC_BACKEND_POSIX) || defined(XOS_IPC_BACKEND_WINDOWS)
#include "backend/io-deadline.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <new>
#include <thread>
#endif

namespace XOS::Ipc {

#if defined(XOS_IPC_BACKEND_POSIX) || defined(XOS_IPC_BACKEND_WINDOWS)
namespace {

/**
 * @brief Reports an error without allowing an observer exception to stop the worker.
 * @param onError Optional application observer.
 * @param error Transport or handler error.
 */
void Report(const TextServer::ErrorHandler& onError, std::error_code error) noexcept {
    if (onError) {
        try {
            onError(error);
        } catch (...) {
            // Continue serving even if the application's error observer fails.
        }
    }
}

/**
 * @brief Preserves native and allocation errors from a failing operation or handler.
 * @return Portable fallback for exceptions without an error code.
 * @pre Called from a catch block.
 */
std::error_code CurrentError() noexcept {
    try {
        throw;
    } catch (const std::system_error& error) {
        return error.code();
    } catch (const std::bad_alloc&) {
        return std::make_error_code(std::errc::not_enough_memory);
    } catch (...) {
        return std::make_error_code(std::errc::io_error);
    }
}

}  // namespace

/**
 * @brief Keeps the stop signal and completion state alive independently of the public handle.
 */
struct TextServer::State {
    /**
     * @brief Adopts the published listener and the callbacks shared by workers.
     * @param listener Listener bound before starting the server.
     * @param handler Application request callback.
     * @param onError Optional failure observer.
     * @param peerTimeout Budget for each accepted connection.
     */
    State(
        Listener                   listener,
        Handler                    handler,
        ErrorHandler               onError,
        Common::Deadline::Duration peerTimeout) noexcept
        : listener_(std::move(listener)),
          handler_(std::move(handler)),
          on_error_(std::move(onError)),
          peer_timeout_(peerTimeout) {
    }

    /**
     * @brief Starts all workers before allowing any of them to accept a client.
     * @param owner Shared ownership handed to each worker.
     * @param concurrent True for parallel callbacks and exchanges.
     * @return Success after startup or a thread creation error.
     */
    Result<void> Launch(const std::shared_ptr<State>& owner, bool concurrent) {
        std::array<std::thread, 4> workers;
        std::unique_lock           starting(mutex_);
        try {
            const auto count = concurrent ? workers.size() : std::size_t{1};
            for (std::size_t index = 0; index < count; ++index) {
                workers[index] = std::thread([owner] { owner->Run(); });
                ++active_workers_;
            }
            for (std::size_t index = 0; index < count; ++index) {
                workers[index].detach();
            }
            return Result<void>::Success();
        } catch (...) {
            const auto error = CurrentError();
            stop_.store(true);
            const bool needsCleanup = active_workers_ != 0;
            starting.unlock();
            for (auto& worker : workers) {
                if (worker.joinable()) {
                    worker.join();
                }
            }
            if (needsCleanup) {
                starting.lock();
                changed_.wait(starting, [this] { return stopped_; });
            }
            return Result<void>::Failure(error);
        }
    }

    /**
     * @brief Accepts exactly one stream at a time on the shared listener.
     * @return Accepted stream or an error before ownership is transferred.
     */
    Result<Channel> Accept() {
        const std::lock_guard accepting(accept_mutex_);
        return listener_.AcceptWithDeadline(
            {Common::Deadline(Common::Deadline::TimePoint::max()), &stop_});
    }

    /**
     * @brief Receives a single request into reusable storage and sends one reply.
     * @param channel Connection owned by the worker.
     * @param request Reusable text buffer.
     * @param deadline Time limit for this exchange.
     * @return Empty on success, or a transport or handler error.
     */
    std::error_code Serve(Channel& channel, std::string& request, Common::Deadline deadline) {
        const Detail::IoDeadline readDeadline(deadline, &stop_);
        const auto               received = channel.ReceiveTextWithDeadline(request, readDeadline);
        if (!received) {
            return received.GetError();
        }
        if (const auto error = readDeadline.Error()) {
            return error;
        }
        const auto reply = handler_(request);
        const auto sent  = channel.SendText(reply, deadline);
        if (!sent) {
            return sent.GetError();
        }
#if defined(XOS_IPC_BACKEND_WINDOWS)
        // Keep the named-pipe instance alive until the request client reads and closes it.
        // A peer that never closes is still bounded by the exchange deadline.
        static_cast<void>(channel.ReceiveTextInto(request, deadline));
#endif
        return {};
    }

    /**
     * @brief Repeatedly accepts and handles one client on this worker.
     */
    void Run() noexcept {
        // Startup holds the mutex until all workers are detached or shutdown is requested.
        {
            const std::lock_guard started(mutex_);
        }
        current_worker_ = this;

        std::string     request;
        std::error_code listenerError;
        try {
            while (!stop_.load()) {
                auto accepted = Accept();
                if (!accepted) {
                    const auto& error = accepted.GetError();
                    if (error == std::errc::operation_canceled) {
                        break;
                    }
                    if (error == std::errc::timed_out || error == std::errc::connection_reset ||
                        error == std::errc::connection_aborted) {
                        continue;
                    }
                    listenerError = error;
                    break;
                }
                if (stop_.load()) {
                    break;
                }
                std::error_code error;
                try {
                    error =
                        Serve(accepted.GetValue(), request, Common::Deadline::After(peer_timeout_));
                } catch (...) {
                    error = CurrentError();
                }
                if (error) {
                    accepted.GetValue().Close();
                    if (error != std::errc::operation_canceled || !stop_.load()) {
                        Report(on_error_, error);
                    }
                }
            }
        } catch (...) {
            listenerError = CurrentError();
        }

        Finish(listenerError);
        current_worker_ = nullptr;
    }

    /**
     * @brief Releases the listener and callbacks once all workers have finished using them.
     * @param error First fatal listener error observed by this worker, or empty on shutdown.
     */
    void Finish(std::error_code error) noexcept {
        stop_.store(true);
        {
            const std::lock_guard lock(mutex_);
            if (error && !listener_error_) {
                listener_error_ = error;
            }
            if (--active_workers_ != 0) {
                return;
            }
        }
        listener_.Close();
        if (listener_error_) {
            Report(on_error_, listener_error_);
        }
        handler_  = nullptr;
        on_error_ = nullptr;
        {
            const std::lock_guard lock(mutex_);
            stopped_ = true;
        }
        changed_.notify_all();
    }

    /**
     * @brief Listener and callbacks retained until the final worker's cleanup.
     */
    Listener                   listener_;
    Handler                    handler_;
    ErrorHandler               on_error_;
    Common::Deadline::Duration peer_timeout_;
    std::mutex                 accept_mutex_;

    /**
     * @brief Shutdown signal and cleanup status. The mutex protects the worker count and error.
     */
    std::atomic<bool>       stop_{false};
    std::mutex              mutex_;
    std::condition_variable changed_;
    std::size_t             active_workers_ = 0;
    std::error_code         listener_error_;
    bool                    stopped_ = false;

    /**
     * @brief Identifies calls to WaitStopped from any of this server's own workers.
     */
    static inline thread_local const State* current_worker_ = nullptr;
};
#endif

/**
 * @brief Adopts the shared stop state returned by the worker startup.
 * @param state State held by the new worker and the returned server.
 */
TextServer::TextServer(std::shared_ptr<State> state) noexcept : state_(std::move(state)) {
}

/**
 * @brief Transfers ownership without stopping the source worker.
 * @param other Source left empty.
 */
TextServer::TextServer(TextServer&& other) noexcept = default;

/**
 * @brief Signals the old worker and takes ownership of the new worker.
 * @param other Source left empty when distinct.
 * @return This object.
 */
TextServer& TextServer::operator=(TextServer&& other) noexcept {
    if (this != &other) {
        Stop();
        state_ = std::move(other.state_);
    }
    return *this;
}

/**
 * @brief Stops the worker asynchronously.
 */
TextServer::~TextServer() {
    Stop();
}

/**
 * @brief Binds the address and transfers it to a callback worker.
 * @param endpoint Address to bind.
 * @param handler Application request callback.
 * @param onError Optional error callback.
 * @param peerTimeout Maximum exchange duration.
 * @return Owned server or an error before accepting work.
 */
Result<TextServer> TextServer::Start(
    const Endpoint&            endpoint,
    Handler                    handler,
    ErrorHandler               onError,
    Common::Deadline::Duration peerTimeout) {
    return StartWorkers(endpoint, std::move(handler), std::move(onError), peerTimeout, false);
}

/**
 * @brief Binds an address and starts a fixed group of independent workers.
 * @param endpoint Address to bind.
 * @param handler Thread-safe application request callback.
 * @param onError Optional thread-safe error callback.
 * @param peerTimeout Maximum exchange duration.
 * @return Owned server or an error before accepting work.
 */
Result<TextServer> TextServer::StartConcurrent(
    const Endpoint&            endpoint,
    Handler                    handler,
    ErrorHandler               onError,
    Common::Deadline::Duration peerTimeout) {
    return StartWorkers(endpoint, std::move(handler), std::move(onError), peerTimeout, true);
}

/**
 * @brief Binds the address and starts the selected workers together.
 * @param endpoint Address to bind.
 * @param handler Application request callback.
 * @param onError Optional error callback.
 * @param peerTimeout Maximum exchange duration.
 * @param concurrent True to serve independent requests concurrently.
 * @return Owned server or an error before accepting work.
 */
Result<TextServer> TextServer::StartWorkers(
    [[maybe_unused]] const Endpoint&            endpoint,
    [[maybe_unused]] Handler                    handler,
    [[maybe_unused]] ErrorHandler               onError,
    [[maybe_unused]] Common::Deadline::Duration peerTimeout,
    [[maybe_unused]] bool                       concurrent) {
#if defined(XOS_IPC_BACKEND_POSIX) || defined(XOS_IPC_BACKEND_WINDOWS)
    if (!handler || peerTimeout <= Common::Deadline::Duration::zero()) {
        return Result<TextServer>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    try {
        auto bound = Listener::Bind(endpoint);
        if (!bound) {
            return Result<TextServer>::Failure(bound.GetError());
        }
        auto state = std::make_shared<State>(
            std::move(bound).GetValue(), std::move(handler), std::move(onError), peerTimeout);
        const auto launched = state->Launch(state, concurrent);
        if (!launched) {
            return Result<TextServer>::Failure(launched.GetError());
        }
        return Result<TextServer>::Success(TextServer(std::move(state)));
    } catch (...) {
        return Result<TextServer>::Failure(CurrentError());
    }
#else
    return Result<TextServer>::Failure(std::make_error_code(std::errc::operation_not_supported));
#endif
}

/**
 * @brief Signals the worker to stop without waiting for it.
 */
void TextServer::Stop() noexcept {
#if defined(XOS_IPC_BACKEND_POSIX) || defined(XOS_IPC_BACKEND_WINDOWS)
    if (state_) {
        state_->stop_.store(true);
    }
#endif
}

/**
 * @brief Waits for the worker to release its listener and callback captures.
 * @param deadline Time limit for this wait.
 * @return True after release, or false if the wait expires or cannot run.
 */
bool TextServer::WaitStopped([[maybe_unused]] Common::Deadline deadline) const noexcept {
#if defined(XOS_IPC_BACKEND_POSIX) || defined(XOS_IPC_BACKEND_WINDOWS)
    if (state_) {
        try {
            std::unique_lock lock(state_->mutex_);
            if (State::current_worker_ == state_.get()) {
                return false;
            }
            return state_->changed_.wait_until(
                lock, deadline.GetTimePoint(), [this] { return state_->stopped_; });
        } catch (...) {
            return false;
        }
    }
#endif
    return true;
}

}  // namespace XOS::Ipc
