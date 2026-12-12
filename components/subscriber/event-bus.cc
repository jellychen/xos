/**
 * @file event-bus.cc
 * @brief Registers callbacks and dispatches events outside the registry lock.
 */

#include "event-bus.h"

#if !defined(XOS_SUBSCRIBER_UNSUPPORTED)
#include "bus-state.h"
#include "listener.h"

#include <deque>
#include <exception>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>

namespace XOS::Subscriber {

namespace {

/**
 * @brief A queued dispatch with storage for a trivial payload or an external owner.
 */
class PostedEvent final {
public:

    /**
     * @brief Retain an externally owned event.
     * @param state Registry that receives the event.
     * @param type Exact type of the payload.
     * @param owned Payload ownership transferred from the posting call.
     */
    PostedEvent(
        std::shared_ptr<Detail::BusState> state,
        std::type_index                   type,
        std::shared_ptr<const void>       owned) noexcept
        : state_(std::move(state)), type_(type), owned_(std::move(owned)), payload_(owned_.get()) {
    }

    /**
     * @brief Copy a trivial event into the queue item.
     * @param state Registry that receives the event.
     * @param type Exact type of the payload.
     * @param payload Source event to copy immediately.
     * @param copy Trivial placement copy for the event's type.
     */
    PostedEvent(
        std::shared_ptr<Detail::BusState> state,
        std::type_index                   type,
        const void*                       payload,
        Detail::InlinePostCopy            copy) noexcept
        : state_(std::move(state)), type_(type), copy_(copy), payload_(copy_(storage_, payload)) {
    }

    /**
     * @brief Move the owner or reconstruct the inline event in its destination storage.
     * @param other Queue item being removed or relocated.
     */
    PostedEvent(PostedEvent&& other) noexcept
        : state_(std::move(other.state_)),
          type_(other.type_),
          owned_(std::move(other.owned_)),
          copy_(other.copy_),
          payload_(copy_ ? copy_(storage_, other.payload_) : owned_.get()) {
    }

    // Keep the registry pinned, the event type available, and any external payload owned.
    std::shared_ptr<Detail::BusState> state_;
    std::type_index                   type_;
    std::shared_ptr<const void>       owned_;

    // Reconstruct inline payloads with their concrete type whenever a queue item moves.
    Detail::InlinePostCopy copy_ = nullptr;
    alignas(std::max_align_t) std::byte storage_[Detail::kInlinePostBytes];
    const void* payload_;
};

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
     * @tparam Args Parameters of a queued event constructor.
     * @param args Registry, type, and payload ownership or inline copy arguments.
     * @throws std::bad_alloc If a burst needs additional storage.
     */
    template <class... Args>
    void Push(Args&&... args) {
        if (!next_) {
            next_.emplace(std::forward<Args>(args)...);
            return;
        }
        if (!overflow_) {
            overflow_.emplace();
        }
        overflow_->emplace_back(std::forward<Args>(args)...);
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

/**
 * @brief Access the active drain pointer for the current thread.
 * @return Thread-local pointer slot, null outside a drain.
 */
PendingPosts*& CurrentPosts() noexcept {
    thread_local PendingPosts* queue = nullptr;
    return queue;
}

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
        const Detail::Lock lock(state->mutex_);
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
    const Detail::Lock                                   lock(state->mutex_);
    if (!state->registry_) {
        return {};
    }

    auto& registry         = *state->registry_;
    auto [entry, inserted] = registry.try_emplace(listener->type_);
    auto& list             = entry->second;
    list.Append(listener);
    if (inserted) {
        if (registry.size() == 1) {
            state->has_listeners_.store(true);
        }
    } else {
        retired        = std::move(list.snapshot_);
        list.observed_ = false;
    }
    return Subscription(listener);
}

/**
 * @brief Dispatch a payload outside the registry lock and propagate the first callback failure.
 * @param owner Registry borrowed until the event can be dispatched.
 * @param type Type used to select the registrations.
 * @param event Address of the original event payload.
 * @param alreadyPinned Whether the caller keeps the registry alive through delivery.
 * @throws std::bad_alloc If a changed listener list cannot be snapshotted.
 * @throws The first exception thrown by an invoked callback.
 */
void EventBus::Dispatch(
    const std::shared_ptr<Detail::BusState>& owner,
    std::type_index                          type,
    const void*                              event,
    bool                                     alreadyPinned) {
    if (!owner->has_listeners_.load()) {
        return;
    }

    // Retain the registry before callbacks can destroy the public bus handle.
    const auto pin   = alreadyPinned ? std::shared_ptr<Detail::BusState>{} : owner;
    auto&      state = *owner;
    // Pin a single listener directly and share immutable snapshots for larger lists.
    std::shared_ptr<Detail::Listener>                    single;
    std::shared_ptr<const Detail::ListenerList::Entries> snapshot;
    Detail::ListenerList::Entries                        transient;
    {
        const Detail::Lock lock(state.mutex_);
        if (!state.registry_) {
            return;
        }
        auto&      registry = *state.registry_;
        const auto found    = registry.find(type);
        if (found == registry.end()) {
            return;
        }
        auto& list = found->second;
        if (list.single_) {
            single = list.single_;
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
        // The mutex publishes the snapshot. The flags only invalidate selected entries.
        if (state.closed_.load(std::memory_order_relaxed)) {
            break;
        }
        if (!listener->active_.load(std::memory_order_relaxed)) {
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
 * @brief Use the caller's trivial payload now or construct it directly in the active queue.
 * @param state Registry pinned until the event is dispatched.
 * @param type Exact type of the event.
 * @param event Address of the trivial value.
 * @param copy Placement constructor for deferred values.
 * @throws std::bad_alloc If the queue or a dispatch snapshot cannot be allocated.
 * @throws The first dispatch failure after the queue has drained.
 */
void EventBus::EnqueueInline(
    std::shared_ptr<Detail::BusState> state,
    std::type_index                   type,
    const void*                       event,
    Detail::InlinePostCopy            copy) {
    if (auto* pending = CurrentPosts()) {
        pending->Push(std::move(state), type, event, copy);
        return;
    }
    DrainPosts(state, type, event, {});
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
    std::shared_ptr<Detail::BusState> state,
    std::type_index                   type,
    std::shared_ptr<const void>       event) {
    // Each item pins its registry and payload until delivery or discard.
    if (auto* pending = CurrentPosts()) {
        pending->Push(std::move(state), type, std::move(event));
        return;
    }
    const void* payload = event.get();
    DrainPosts(state, type, payload, std::move(event));
}

/**
 * @brief Dispatch the initial event directly, followed by any deferred events in FIFO order.
 * @param state Registry pinned by the caller for the initial dispatch.
 * @param type Exact type of the initial event.
 * @param event Initial payload valid through its dispatch.
 * @param owned Optional owner for the initial payload.
 * @throws The first dispatch failure after draining all queued work.
 */
void EventBus::DrainPosts(
    const std::shared_ptr<Detail::BusState>& state,
    std::type_index                          type,
    const void*                              event,
    std::shared_ptr<const void>              owned) {
    // The stack queue only needs a slot when user code actually defers an event.
    PendingPosts   queue;
    PendingPosts*& pending = CurrentPosts();
    pending                = &queue;

    // Save the first failure in this drain while allowing all later events to run.
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    std::exception_ptr firstFailure;
#endif
    const auto dispatch = [&](const std::shared_ptr<Detail::BusState>& registry,
                              std::type_index                          key,
                              const void*                              payload) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        try {
            Dispatch(registry, key, payload, true);
        } catch (...) {
            if (!firstFailure) {
                firstFailure = std::current_exception();
            }
        }
#else
        Dispatch(registry, key, payload, true);
#endif
    };
    dispatch(state, type, event);

    // A payload destructor may post too. Keep the queue active while destroying each payload.
    owned.reset();
    while (queue.next_) {
        const auto item = queue.Pop();
        dispatch(item.state_, item.type_, item.payload_);
    }
    pending = nullptr;
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    if (firstFailure) {
        std::rethrow_exception(firstFailure);
    }
#endif
}

}  // namespace XOS::Subscriber
#endif
