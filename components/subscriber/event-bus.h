/**
 * @file event-bus.h
 * @brief Provides typed, synchronous event delivery between modules.
 */

#ifndef XOS_SUBSCRIBER_EVENT_BUS_H
#define XOS_SUBSCRIBER_EVENT_BUS_H

#include "system-support.h"
#include "subscription.h"

#if !defined(XOS_SUBSCRIBER_UNSUPPORTED)
#include "typed-listener.h"

#include <cstddef>
#include <memory>
#include <new>
#include <type_traits>
#include <typeindex>
#include <utility>
#endif

namespace XOS::Subscriber {

#if !defined(XOS_SUBSCRIBER_UNSUPPORTED)
namespace Detail {

/**
 * @brief Payload storage available directly in a queued post.
 */
inline constexpr std::size_t kInlinePostBytes = 32;

/**
 * @brief Constructs an inline event and returns its address without invoking user code.
 */
using InlinePostCopy = const void* (*)(void* destination, const void* source) noexcept;

}  // namespace Detail
#endif

/**
 * @brief Routes each event to the callbacks registered for its exact C++ type.
 * @details Bus operations can run concurrently. Callbacks execute on the publishing thread
 *          without the bus lock and can publish, subscribe, or unsubscribe recursively.
 *          Concurrent publishes can invoke the same callback concurrently. Synchronize any
 *          mutable state shared by those invocations. Use Post() for event chains that should
 *          drain iteratively. Keep a local bus alive when calling it from another thread.
 *          Callback exceptions propagate on builds with C++ exception support.
 *          Unsupported builds behave like a permanently closed bus and never copy arguments.
 */
class EventBus final {
public:

    /**
     * @brief Create an independent bus with no subscriptions.
     * @throws std::bad_alloc If the registry cannot be allocated.
     */
#if defined(XOS_SUBSCRIBER_UNSUPPORTED)
    EventBus() = default;
#else
    EventBus();
#endif

    /**
     * @brief Release this bus and invalidate its remaining subscriptions.
     */
#if defined(XOS_SUBSCRIBER_UNSUPPORTED)
    ~EventBus() = default;
#else
    ~EventBus();
#endif

    /**
     * @brief Forbid copying a bus.
     * @param other Bus that would be copied.
     */
    EventBus(const EventBus& other) = delete;

    /**
     * @brief Forbid copy assignment between buses.
     * @param other Bus that would be copied.
     * @return The destination bus if assignment were supported.
     */
    EventBus& operator=(const EventBus& other) = delete;

    /**
     * @brief Obtain the lazily initialized bus shared by modules in this process.
     * @return The process-lifetime bus, also available during static destruction.
     * @throws std::bad_alloc If initialization cannot allocate the bus.
     */
    [[nodiscard]] static EventBus& Global();

    /**
     * @brief Permanently close the bus and cancel all registrations.
     * @details Safe to repeat and to call from a callback. Deliveries already selected may
     *          continue. Subsequent subscriptions are inactive and events have no recipients.
     */
    void Close() noexcept;

#if defined(XOS_SUBSCRIBER_UNSUPPORTED)
    /**
     * @brief Leave the callable untouched when no runtime is available.
     * @tparam Event Requested payload type.
     * @tparam Callback Caller-owned callable type.
     * @return An inactive token.
     */
    template <class Event, class Callback>
    [[nodiscard]] Subscription Subscribe(Callback&&) {
        return {};
    }

    /**
     * @brief Ignore the borrowed event without inspecting its type.
     * @tparam Event Caller-owned event type.
     */
    template <class Event>
    void Publish(const Event&) const {
    }

    /**
     * @brief Ignore the event without copying it or taking ownership.
     * @tparam Event Caller-owned event type.
     */
    template <class Event>
    void Post(Event&&) const {
    }
#else
    /**
     * @brief Register a callback for events of one type.
     * @tparam Event Complete, unqualified event type.
     * @tparam Callback Callable type accepting a const reference to the event.
     * @param callback Callback to copy from an lvalue or move from an rvalue.
     * @return An owning token, or an inactive token if the bus is closed or a null pointer is
     *         supplied in a build without exception support.
     * @details A registration becomes eligible for concurrent publishes before this call returns.
     * @throws std::invalid_argument If a function pointer is null and exceptions are enabled.
     * @throws std::bad_alloc If the registration cannot be allocated.
     * @throws Any exception from constructing the stored callable.
     */
    template <class Event, class Callback>
        requires(
            std::is_object_v<Event> && !std::is_array_v<Event> &&
            std::is_same_v<Event, std::remove_cv_t<Event>> &&
            std::is_constructible_v<std::decay_t<Callback>, Callback> &&
            std::is_invocable_v<std::decay_t<Callback>&, const Event&>)
    [[nodiscard]] Subscription Subscribe(Callback&& callback) {
        // A null function pointer may satisfy the signature without being callable.
        if constexpr (std::is_pointer_v<std::remove_reference_t<Callback>>) {
            if (callback == nullptr) {
                return RejectNullCallback();
            }
        }

        // Retain the bus state before constructing the target, which can reenter the bus.
        using Listener   = Detail::TypedListener<Event, std::decay_t<Callback>>;
        const auto state = state_;
        return Register(state, std::make_shared<Listener>(state, std::forward<Callback>(callback)));
    }

    /**
     * @brief Deliver an event synchronously in subscriber registration order.
     * @tparam Event Complete, unqualified event type, usually deduced from the argument.
     * @param event Payload borrowed for the duration of this call.
     * @details Each call takes its own snapshot. Registrations added during delivery are
     *          eligible for subsequent calls, including nested publishes. A cancelled
     *          registration is skipped if its delivery has yet to be selected.
     * @throws std::bad_alloc If a changed listener list cannot be snapshotted.
     * @throws The first callback exception, after the other eligible callbacks have been called.
     */
    template <class Event>
        requires(
            std::is_object_v<Event> && !std::is_array_v<Event> &&
            std::is_same_v<Event, std::remove_cv_t<Event>>)
    void Publish(const Event& event) const {
        Dispatch(state_, typeid(Event), std::addressof(event));
    }

    /**
     * @brief Enqueue an owned event on the calling thread.
     * @tparam Event Event type and value category inferred from the payload.
     * @param event Payload to copy from an lvalue or move from an rvalue.
     * @details The outermost Post() on this thread drains the queue in FIFO order, including
     *          posts to other buses. A nested Post() returns after enqueueing. Each event takes
     *          its registration snapshot when dispatched. Closed buses skip queued events.
     *          Different posting threads have independent queues.
     * @throws std::bad_alloc If the payload, queue entry, or snapshot cannot be allocated.
     * @throws Any exception from constructing the owned event.
     * @throws The first dispatch failure from the outermost call after it drains the queue.
     */
    template <class Event>
        requires(
            std::is_object_v<std::remove_cvref_t<Event>> &&
            !std::is_array_v<std::remove_cvref_t<Event>> &&
            std::is_constructible_v<std::remove_cvref_t<Event>, Event>)
    void Post(Event&& event) const {
        // Retain the bus state before invoking a user-defined copy or move constructor.
        using Payload = std::remove_cvref_t<Event>;
        auto state    = state_;

        // Small trivial events can use the stack or the queue's own storage.
        if constexpr (
            sizeof(Payload) <= Detail::kInlinePostBytes &&
            alignof(Payload) <= alignof(std::max_align_t) &&
            std::is_trivially_constructible_v<Payload, Event> &&
            std::is_trivially_copy_constructible_v<Payload> &&
            std::is_trivially_destructible_v<Payload>) {
            const Payload payload(std::forward<Event>(event));
            EnqueueInline(
                std::move(state),
                typeid(Payload),
                std::addressof(payload),
                [](void* destination, const void* source) noexcept -> const void* {
                    return ::new (destination) Payload(*static_cast<const Payload*>(source));
                });
        } else {
            Enqueue(
                std::move(state),
                typeid(Payload),
                std::make_shared<Payload>(std::forward<Event>(event)));
        }
    }

private:

    /**
     * @brief Reject a null function pointer without creating a registration.
     * @return An inactive token in a build without exception support.
     * @throws std::invalid_argument In a build with exception support.
     */
    [[nodiscard]] static Subscription RejectNullCallback();

    /**
     * @brief Add the constructed listener to the registry and create its token.
     * @param state Registry to update.
     * @param listener Listener with a constructed callable and matching registry.
     * @return The token responsible for removing the registration, or an empty token if closed.
     * @throws std::bad_alloc If the registration cannot be allocated.
     */
    [[nodiscard]] static Subscription Register(
        const std::shared_ptr<Detail::BusState>& state,
        const std::shared_ptr<Detail::Listener>& listener);

    /**
     * @brief Deliver a borrowed payload to a snapshot of the matching registrations.
     * @param owner Registry borrowed until dispatch acquires its own ownership.
     * @param type Exact event type at the payload address.
     * @param event Payload valid for the entire dispatch.
     * @param alreadyPinned Whether the caller keeps the registry alive through delivery.
     * @throws std::bad_alloc If the snapshot cannot be allocated.
     * @throws The first failure reported by an invoked callback.
     */
    static void Dispatch(
        const std::shared_ptr<Detail::BusState>& owner,
        std::type_index                          type,
        const void*                              event,
        bool                                     alreadyPinned = false);

    /**
     * @brief Post a trivial payload using inline storage if deferred.
     * @param state Registry retained until delivery.
     * @param type Exact type of the payload.
     * @param event Payload borrowed until dispatch or copied into the queue.
     * @param copy Placement construction for the payload's concrete type.
     * @throws std::bad_alloc If the queue needs additional storage.
     * @throws The first dispatch failure after all queued events have been processed.
     */
    static void EnqueueInline(
        std::shared_ptr<Detail::BusState> state,
        std::type_index                   type,
        const void*                       event,
        Detail::InlinePostCopy            copy);

    /**
     * @brief Queue an owned payload and drain the thread's queue at the outermost post.
     * @param state Registry retained until delivery or cancellation.
     * @param type Exact type of the owned event.
     * @param event Payload retained in the queue.
     * @throws std::bad_alloc If the event cannot be queued or dispatched.
     * @throws The first dispatch failure after all queued events have been processed.
     */
    static void Enqueue(
        std::shared_ptr<Detail::BusState> state,
        std::type_index                   type,
        std::shared_ptr<const void>       event);

    /**
     * @brief Dispatch the initial event and drain any deferred posts it generates.
     * @param state Registry retained by the outer call.
     * @param type Exact type of the initial event.
     * @param event Initial payload valid through its dispatch.
     * @param owned Initial event ownership, if any, released before dispatching deferred events.
     * @throws The first dispatch failure after all queued events have been processed.
     */
    static void DrainPosts(
        const std::shared_ptr<Detail::BusState>& state,
        std::type_index                          type,
        const void*                              event,
        std::shared_ptr<const void>              owned);

    /**
     * @brief Owns the registry and allows subscription operations to borrow it temporarily.
     */
    const std::shared_ptr<Detail::BusState> state_;
#endif
};

}  // namespace XOS::Subscriber

#endif  // XOS_SUBSCRIBER_EVENT_BUS_H
