/**
 * @file text-server.cc
 * @brief Owns the callback listener's transport loop and bounded shutdown coordination.
 */

#include "text-server.h"

#include "backend/target.h"

#include <utility>

#if defined(XOS_IPC_BACKEND_POSIX) || defined(XOS_IPC_BACKEND_WINDOWS)
#include "backend/io-deadline.h"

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
     * @brief Receives a single request into reusable storage and sends one reply.
     * @param channel Connection owned by the worker.
     * @param request Reusable text buffer.
     * @param handler Application request callback.
     * @param deadline Time limit for this exchange.
     * @return Empty on success, or a transport or handler error.
     */
    std::error_code Serve(
        Channel&         channel,
        std::string&     request,
        const Handler&   handler,
        Common::Deadline deadline) {
        const Detail::IoDeadline readDeadline(deadline, &stop_);
        const auto               received = channel.ReceiveTextWithDeadline(request, readDeadline);
        if (!received) {
            return received.GetError();
        }
        if (const auto error = readDeadline.Error()) {
            return error;
        }
        const auto reply = handler(request);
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
     * @brief Dispatches one client at a time and releases all resources before publishing stop.
     * @param listener Published address, owned by the worker closure.
     * @param handler Application request callback.
     * @param onError Optional observer of failures.
     * @param peerTimeout Absolute budget for each exchange, measured from acceptance.
     */
    void Run(
        Listener&                  listener,
        Handler&                   handler,
        ErrorHandler&              onError,
        Common::Deadline::Duration peerTimeout) noexcept {
        // Startup holds the mutex until the thread has been detached or shutdown was requested.
        {
            const std::lock_guard started(mutex_);
        }

        std::string     request;
        std::error_code listenerError;
        try {
            while (!stop_.load()) {
                auto accepted = listener.AcceptWithDeadline(
                    {Common::Deadline(Common::Deadline::TimePoint::max()), &stop_});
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
                    error = Serve(
                        accepted.GetValue(),
                        request,
                        handler,
                        Common::Deadline::After(peerTimeout));
                } catch (...) {
                    error = CurrentError();
                }
                if (error) {
                    accepted.GetValue().Close();
                    if (error != std::errc::operation_canceled || !stop_.load()) {
                        Report(onError, error);
                    }
                }
            }
        } catch (...) {
            listenerError = CurrentError();
        }

        listener.Close();
        if (listenerError) {
            Report(onError, listenerError);
        }
        handler = nullptr;
        onError = nullptr;
        {
            const std::lock_guard lock(mutex_);
            stopped_ = true;
        }
        changed_.notify_all();
    }

    /**
     * @brief Shutdown signal, worker identity, and completion state observed by waiters.
     */
    std::atomic<bool>       stop_{false};
    std::mutex              mutex_;
    std::condition_variable changed_;
    std::thread::id         worker_;
    bool                    stopped_ = false;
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
    [[maybe_unused]] const Endpoint&            endpoint,
    [[maybe_unused]] Handler                    handler,
    [[maybe_unused]] ErrorHandler               onError,
    [[maybe_unused]] Common::Deadline::Duration peerTimeout) {
#if defined(XOS_IPC_BACKEND_POSIX) || defined(XOS_IPC_BACKEND_WINDOWS)
    if (!handler || peerTimeout <= Common::Deadline::Duration::zero()) {
        return Result<TextServer>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    try {
        auto bound = Listener::Bind(endpoint);
        if (!bound) {
            return Result<TextServer>::Failure(bound.GetError());
        }
        auto             state = std::make_shared<State>();
        std::unique_lock lock(state->mutex_);
        std::thread      worker(
            [state,
             listener = std::move(bound).GetValue(),
             handler  = std::move(handler),
             onError  = std::move(onError),
             peerTimeout]() mutable { state->Run(listener, handler, onError, peerTimeout); });
        state->worker_ = worker.get_id();
        try {
            worker.detach();
        } catch (...) {
            state->stop_.store(true);
            lock.unlock();
            worker.join();
            throw;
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
            if (state_->worker_ == std::this_thread::get_id() && !state_->stopped_) {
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
