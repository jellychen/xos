/**
 * @file request-animation-frame.cc
 * @brief Detach pending batches before invoking user callbacks.
 */

#include "request-animation-frame.h"

#include "platform/backend.h"

#include <list>
#include <map>
#include <unordered_map>
#include <utility>

namespace XOS::Animation {

namespace {

/**
 * @brief A queued callback and its independently observable state.
 */
struct Request {
    /**
     * @brief State retained even when the caller discards the handle.
     */
    std::shared_ptr<FrameState> state_;
    /**
     * @brief Owned callable released on cancellation or dispatch.
     */
    Callback callback_;
};

/**
 * @brief Registration order within a native refresh cycle.
 */
class Batch {
public:

    /**
     * @brief Borrowed source identity used to retire the window index.
     */
    void* window_ = nullptr;

    /**
     * @brief Stable list nodes preserve insertion order across cancellation.
     */
    std::list<Request> requests_;

    /**
     * @brief Optional native cleanup for an abandoned batch.
     */
    std::function<void()> cancel_;
};

/**
 * @brief Reverse index for direct cancellation without scanning other windows or callbacks.
 */
using Position = std::pair<Detail::RequestId, std::list<Request>::iterator>;
thread_local std::unordered_map<FrameState*, Position> positions;

/**
 * @brief Window to outstanding notification, notification to ordered requests and ticket counter.
 */
thread_local std::map<void*, Detail::RequestId> sources;
thread_local std::map<Detail::RequestId, Batch> batches;
thread_local Detail::RequestId                  sequence = 0;

}

/**
 * @brief Queue one UI callback. Re-register inside it to animate continuously.
 * @param callback Copied callable receiving monotonic milliseconds. Do not throw.
 * @param window Borrowed native window until delivery or cancellation. Null selects the primary
 * display.
 * @return A copyable handle tracking this request, including scheduling failures.
 */
[[nodiscard]] FrameHandle RequestAnimationFrame(const Callback& callback, void* window) {
    /*
     * Preserve null as a separate primary-display queue, independent of focus changes.
     */
    FrameHandle handle;
    if (!callback) {
        return handle;
    }

    /*
     * Copy application objects before touching the queue to allow reentrant copy constructors.
     */
    handle.state_ = std::make_shared<FrameState>(FrameState::PENDING);
    Request request{handle.state_, callback};
    if (auto source = sources.find(window); source != sources.end()) {
        auto& batch = batches.at(source->second);
        auto  item  = batch.requests_.insert(batch.requests_.end(), std::move(request));
        positions.emplace(handle.state_.get(), Position{source->second, item});
        return handle;
    }

    /*
     * Keep zero reserved for backends using pointer-sized callback contexts.
     */
    do {
        ++sequence;
    } while (!sequence || batches.contains(sequence));
    const auto ticket = sequence;
    sources.emplace(window, ticket);
    auto& batch   = batches[ticket];
    batch.window_ = window;
    batch.requests_.push_back(std::move(request));
    positions.emplace(handle.state_.get(), Position{ticket, batch.requests_.begin()});

    /*
     * Roll back both indexes before releasing captured application objects.
     */
    const auto result = Detail::Schedule(ticket, window);
    if (result != DisplayStatus::OK) {
        *handle.state_ =
            result == DisplayStatus::UNSUPPORTED ? FrameState::UNSUPPORTED : FrameState::FAILED;
        sources.erase(window);
        positions.erase(handle.state_.get());
        auto discarded = batches.extract(ticket);
    }
    return handle;
}

/**
 * @brief Cancel a pending callback on its UI thread. Safe to repeat or call during dispatch.
 * @param handle Any copy of the original handle. Other states are unchanged.
 */
void CancelAnimationFrame(const FrameHandle& handle) noexcept {
    if (GetAnimationFrameStatus(handle) != FrameState::PENDING) {
        return;
    }

    /*
     * Detached callbacks are checked immediately before execution. Pending ones can also
     * release their captures now without invalidating an active dispatch iterator.
     */
    *handle.state_ = FrameState::CANCELLED;
    auto position  = positions.extract(handle.state_.get());
    if (position.empty()) {
        return;
    }

    /*
     * Detach all indexes before invoking platform teardown or user capture destructors.
     */
    const auto [ticket, item] = position.mapped();
    auto found                = batches.find(ticket);
    if (found == batches.end()) {
        return;
    }
    auto& batch    = found->second;
    auto  released = std::move(item->callback_);
    batch.requests_.erase(item);
    if (batch.requests_.empty()) {
        sources.erase(batch.window_);
        auto removed = batches.extract(found);
        if (removed.mapped().cancel_) {
            removed.mapped().cancel_();
        }
    }
}

/**
 * @brief Inspect a request on its UI thread, even after delivery.
 * @param handle Original handle or a copy.
 * @return Current state or INVALID for an empty handle.
 */
[[nodiscard]] FrameState GetAnimationFrameStatus(const FrameHandle& handle) noexcept {
    return handle.state_ ? *handle.state_ : FrameState::INVALID;
}

namespace Detail {

/**
 * @brief Attach optional native cancellation to the last outstanding request.
 * @param ticket Identifier of the batch being armed.
 * @param cancel Owned action executed only on explicit cancellation, on the UI thread.
 */
void SetCancellation(RequestId ticket, std::function<void()> cancel) {
    if (auto found = batches.find(ticket); found != batches.end()) {
        found->second.cancel_ = std::move(cancel);
    }
}

/**
 * @brief Release an interrupted native batch without invoking its callbacks.
 * @param ticket Original source identifier. Completed tickets are ignored.
 */
void Fail(RequestId ticket) noexcept {
    /*
     * A native destroy notifier also runs after successful delivery.
     */
    auto lost = batches.extract(ticket);
    if (lost.empty()) {
        return;
    }
    sources.erase(lost.mapped().window_);
    for (auto& request : lost.mapped().requests_) {
        positions.erase(request.state_.get());
        *request.state_ = FrameState::FAILED;
    }
}

/**
 * @brief Dispatch a frozen batch. Stale notifications after cancellation are harmless.
 * @param ticket Identifier supplied to Schedule.
 * @param milliseconds Native frame timestamp shared across the batch.
 */
void Deliver(RequestId ticket, double milliseconds) {
    /*
     * Detach first so callback registrations cannot extend the frame being processed.
     */
    auto ready = batches.extract(ticket);
    if (ready.empty()) {
        return;
    }
    sources.erase(ready.mapped().window_);

    /*
     * Earlier callbacks can cancel later callbacks from this very frame.
     */
    for (auto& request : ready.mapped().requests_) {
        positions.erase(request.state_.get());
        if (*request.state_ == FrameState::PENDING) {
            *request.state_ = FrameState::RUNNING;
            /*
             * Do not unwind into a platform callback or drop unrelated requests.
             */
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
            try {
                request.callback_(milliseconds);
            } catch (...) {
                *request.state_ = FrameState::FAILED;
                continue;
            }
#else
            request.callback_(milliseconds);
#endif
            *request.state_ = FrameState::COMPLETED;
        }
    }
}

}

}
