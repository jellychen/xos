/**
 * @file event-bus.cc
 * @brief Registers callbacks and dispatches events outside the registry lock.
 */

#include "event-bus.h"
#include "bus-state.h"
#include "listener.h"

#include <deque>
#include <exception>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace XOS::Subscriber {

namespace {

/**
 * @brief A queued dispatch carrying its registry, event type, and owned payload.
 */
using PostedEvent =
    std::tuple<std::shared_ptr<Detail::BusState>, std::type_index, std::shared_ptr<const void>>;

/**
 * @brief Thread-local FIFO with one inline slot for the common single-successor case.
 */
struct PendingPosts {
    /**
     * @brief Next event ready for delivery.
     */
    std::optional<PostedEvent> next_;

    /**
     * @brief Additional pending events, allocated only when a callback posts a burst.
     */
    std::optional<std::deque<PostedEvent>> overflow_;

    /**
     * @brief Append an event behind the current pending work.
     * @param item Owned event to move into the queue.
     * @throws std::bad_alloc If a burst needs additional storage.
     */
    void Push(PostedEvent&& item) {
        if (!next_) {
            next_.emplace(std::move(item));
            return;
        }
        if (!overflow_) {
            overflow_.emplace();
        }
        overflow_->push_back(std::move(item));
    }

    /**
     * @brief Remove the next event before running any callbacks for it.
     * @return The queued event and its retained ownership.
     * @pre The inline slot holds an event.
     */
    PostedEvent Pop() noexcept {
        auto item = std::move(*next_);
        if (overflow_ && !overflow_->empty()) {
            next_.emplace(std::move(overflow_->front()));
            overflow_->pop_front();
        } else {
            next_.reset();
        }
        return item;
    }
};

}  // namespace

/**
 * @brief Allocate an empty registry for this bus.
 * @throws std::bad_alloc If the registry cannot be allocated.
 */
EventBus::EventBus() : state_(std::make_shared<Detail::BusState>()) {
}

/**
 * @brief Release the registry and its callbacks.
 */
EventBus::~EventBus() {
    Close();
}

/**
 * @brief Initialize the shared bus once and retain it through static destruction.
 * @return The process-wide event bus.
 * @throws std::bad_alloc If initialization fails.
 */
EventBus& EventBus::Global() {
    // Modules can access the bus even when their static objects are being destroyed.
    static EventBus* const bus = new EventBus();
    return *bus;
}

/**
 * @brief Stop all future admissions and release the registered callbacks outside the lock.
 */
void EventBus::Close() noexcept {
    // Retain the registry while capture destructors can call back into the bus.
    const auto                                  state = state_;
    std::unique_ptr<Detail::BusState::Registry> retired;
    {
        const std::lock_guard lock(state->mutex_);
        state->closed_.store(true);
        state->has_listeners_.store(false);
        retired = std::move(state->registry_);
    }
}

/**
 * @brief Reject a null function pointer using the selected exception mode.
 * @return An inactive token in a build without exception support.
 * @throws std::invalid_argument In a build with exception support.
 */
Subscription EventBus::RejectNullCallback() {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    throw std::invalid_argument("Event callback must not be null");
#else
    return {};
#endif
}

/**
 * @brief Append a listener to its type's list and return the listener's token.
 * @param state Registry retained by the subscription operation.
 * @param listener Constructed listener pinned by the caller across the registry update.
 * @return A token tied to the new listener, or an empty token after closure.
 * @throws std::bad_alloc If the listener or its registry entry cannot be allocated.
 */
Subscription EventBus::Register(
    const std::shared_ptr<Detail::BusState>& state,
    const std::shared_ptr<Detail::Listener>& listener) {
    // Drop the previous snapshot after the mutex, like any other retained callback storage.
    std::shared_ptr<const Detail::ListenerList::Entries> retired;
    const std::lock_guard                                lock(state->mutex_);
    if (!state->registry_) {
        return {};
    }

    auto&      registry = *state->registry_;
    const auto found    = registry.find(listener->type_);
    if (found == registry.end()) {
        registry.emplace(listener->type_, Detail::ListenerList{{listener}});
        if (registry.size() == 1) {
            state->has_listeners_.store(true);
        }
    } else {
        found->second.entries_.push_back(listener);
        retired                 = std::move(found->second.snapshot_);
        found->second.observed_ = false;
    }
    return Subscription(listener);
}

/**
 * @brief Dispatch a payload outside the registry lock and propagate the first callback failure.
 * @param owner Registry borrowed until the event can be dispatched.
 * @param type Type used to select the registrations.
 * @param event Address of the original event payload.
 * @throws std::bad_alloc If a changed listener list cannot be snapshotted.
 * @throws The first exception thrown by an invoked callback.
 */
void EventBus::Dispatch(
    const std::shared_ptr<Detail::BusState>& owner,
    std::type_index                          type,
    const void*                              event) {
    if (!owner->has_listeners_.load()) {
        return;
    }

    // Retain the registry before callbacks can destroy the public bus handle.
    const auto state = owner;
    // Pin a single listener directly and share immutable snapshots for larger lists.
    std::shared_ptr<Detail::Listener>                    single;
    std::shared_ptr<const Detail::ListenerList::Entries> snapshot;
    Detail::ListenerList::Entries                        transient;
    {
        const std::lock_guard lock(state->mutex_);
        if (!state->registry_) {
            return;
        }
        auto&      registry = *state->registry_;
        const auto found    = registry.find(type);
        if (found == registry.end()) {
            return;
        }
        auto& list = found->second;
        if (list.entries_.size() == 1) {
            single = list.entries_.front();
        } else if (!list.observed_) {
            // A list that changes for every publish only needs a temporary copy.
            transient      = list.entries_;
            list.observed_ = true;
        } else {
            if (!list.snapshot_) {
                list.snapshot_ =
                    std::make_shared<const Detail::ListenerList::Entries>(list.entries_);
            }
            snapshot = list.snapshot_;
        }
    }

    // Preserve the first failure while giving the remaining registrations a chance to run.
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    std::exception_ptr firstFailure;
#endif
    const auto listeners = single ? std::span(&std::as_const(single), 1)
                                  : std::span(snapshot ? *snapshot : std::as_const(transient));
    for (const auto& listener : listeners) {
        if (state->closed_.load()) {
            break;
        }
        if (!listener->active_.load()) {
            continue;
        }
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        try {
            listener->invoke_(*listener, event);
        } catch (...) {
            if (!firstFailure) {
                firstFailure = std::current_exception();
            }
        }
#else
        listener->invoke_(*listener, event);
#endif
    }
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    if (firstFailure) {
        std::rethrow_exception(firstFailure);
    }
#endif
}

/**
 * @brief Drain owned deliveries iteratively across buses on the current posting thread.
 * @param state Target bus registry for this delivery.
 * @param type Exact type stored by the owned payload.
 * @param event Payload transferred into the delivery queue.
 * @throws std::bad_alloc If the queue or a dispatch snapshot cannot be allocated.
 * @throws The first dispatch failure after the queue has drained.
 */
void EventBus::Enqueue(
    const std::shared_ptr<Detail::BusState>& state,
    std::type_index                          type,
    std::shared_ptr<const void>              event) {
    // Each item pins its registry and payload until delivery or discard.
    thread_local PendingPosts* pending = nullptr;
    if (pending) {
        pending->Push({state, type, std::move(event)});
        return;
    }

    // Install the stack-owned queue before invoking the first event's callbacks.
    PendingPosts queue;
    queue.Push({state, type, std::move(event)});
    pending = &queue;

    // Removing each item before dispatch lets callbacks append safely to the same queue.
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    std::exception_ptr firstFailure;
#endif
    while (queue.next_) {
        auto [target, eventType, payload] = queue.Pop();
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        try {
            Dispatch(target, eventType, payload.get());
        } catch (...) {
            if (!firstFailure) {
                firstFailure = std::current_exception();
            }
        }
#else
        Dispatch(target, eventType, payload.get());
#endif
    }
    pending = nullptr;
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    if (firstFailure) {
        std::rethrow_exception(firstFailure);
    }
#endif
}

}  // namespace XOS::Subscriber
