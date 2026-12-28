/**
 * @file window.h
 * @brief Deliver typed events on the window's UI sequence without feedback loops.
 */

#ifndef APP_SR3D_EVENT_WINDOW_H
#define APP_SR3D_EVENT_WINDOW_H

#include "common/functional/scope-exit.h"
#include "common/thread/sequenced-task-runner.h"
#include "components/subscriber/event-bus.h"

#if defined(XOS_SUBSCRIBER_UNSUPPORTED)
#error "Sr3D requires the subscriber runtime. Refresh the Xmake configuration for this platform."
#endif

#include <functional>
#include <memory>
#include <stdexcept>
#include <thread>
#include <typeindex>
#include <utility>

namespace XOS::Sr3d::Detail {

/**
 * @brief One channel per native window. Construct and destroy UI listeners on the UI thread.
 * @details Each emission checks its ancestors only. Separate input, animation frames and
 *          sibling subscribers can publish the same topic independently.
 */
class WindowEvents final {
private:

    /**
     * @brief An immutable link shared by continuations. No listener or payload is retained.
     */
    struct Delivery {
        /**
         * @brief Weak ownership distinguishes a reopened window from its previous instance.
         */
        std::weak_ptr<Subscriber::EventBus> window_;
        /**
         * @brief Exact event type and optional command discriminator, independent of data.
         */
        std::type_index type_;
        int             kind_;
        /**
         * @brief Ancestry for this branch, shared across asynchronous handoffs.
         */
        std::shared_ptr<const Delivery> parent_;
    };

    using Path = std::shared_ptr<const Delivery>;

    /**
     * @brief Only the active stack is thread-local. Queued tasks own their immutable paths.
     */
    static thread_local Path current_;

    /**
     * @brief Install one branch on the calling thread for the duration of a callback.
     * @param path Ancestry captured when the work was scheduled.
     * @return Guard restoring the interrupted delivery on every exit path.
     */
    [[nodiscard]] static auto Activate(const Path& path) noexcept {
        return Common::ScopeExit([previous = std::exchange(current_, path)]() mutable noexcept {
            current_ = std::move(previous);
        });
    }

public:

    /**
     * @brief Capture the creating UI thread and its event loop.
     * @param runner Application task sequence for worker handoff.
     */
    explicit WindowEvents(Common::SequencedTaskRunner runner)
        : runner_(std::move(runner)), owner_(std::this_thread::get_id()) {
    }

    /**
     * @brief Register a receiver scoped to the returned lifetime token.
     * @tparam Event Exact event type delivered by the bus.
     * @tparam Handler Callable accepting a borrowed event.
     * @param handler UI-thread listener.
     * @return Subscription to retain for the lifetime of the receiver.
     */
    template <class Event, class Handler>
    [[nodiscard]] Subscriber::Subscription Subscribe(Handler&& handler) {
        return bus_->Subscribe<Event>(std::forward<Handler>(handler));
    }

    /**
     * @brief Deliver a UI event unless the same window and topic are already on its path.
     * @tparam Event Window event type.
     * @param event Borrowed payload on the UI thread.
     * @return False for a feedback loop. True when the bus accepted the event.
     * @throws std::logic_error If called outside the UI thread.
     */
    template <class Event>
    bool Publish(const Event& event) const {
        if (owner_ != std::this_thread::get_id()) {
            throw std::logic_error("Use WindowEvents::TryPost from a worker thread");
        }
        const auto path = Extend(event);
        if (!path) {
            return false;
        }
        Deliver(path, event);
        return true;
    }

    /**
     * @brief Queue a snapshot and its ancestry without retaining the target window.
     * @tparam Event Immutable event type with owned fields.
     * @param event Snapshot to enqueue.
     * @return False before enqueueing a cycle, on shutdown or on queue saturation.
     */
    template <class Event>
    [[nodiscard]] bool TryPost(Event event) const {
        auto path = Extend(event);
        if (!path) {
            return false;
        }
        return runner_.TryPost(Common::TaskQueue::Task(
            [path = std::move(path), event = std::move(event)] { Deliver(path, event); }));
    }

    /**
     * @brief Preserve the originating event path across an external scheduler or worker.
     * @tparam Callback Callable invoked later, possibly once per frame.
     * @param callback Operation to wrap at the point of scheduling.
     * @return A callable that restores the caller's context even if the operation throws.
     * @details TryPost already carries the path. Use this for other asynchronous continuations.
     */
    template <class Callback>
    [[nodiscard]] static auto Continue(Callback callback) {
        return [path     = current_,
                callback = std::move(callback)](auto&&... args) mutable -> decltype(auto) {
            const auto restore = Activate(path);
            return std::invoke(callback, std::forward<decltype(args)>(args)...);
        };
    }

private:

    /**
     * @brief Extend the current branch without mutating sibling or parent paths.
     * @tparam Event Published type, optionally multiplexing commands via EventKind().
     * @param event Snapshot whose type and command define the topic.
     * @return Empty when this window has already received this topic on the current path.
     */
    template <class Event>
    [[nodiscard]] Path Extend(const Event& event) const {
        const std::type_index type(typeid(Event));
        int                   kind = 0;
        if constexpr (requires { event.EventKind(); }) {
            kind = static_cast<int>(event.EventKind());
        }
        for (auto link = current_.get(); link; link = link->parent_.get()) {
            if (link->type_ == type && link->kind_ == kind && link->window_.lock() == bus_) {
                return {};
            }
        }
        return std::make_shared<const Delivery>(bus_, type, kind, current_);
    }

    /**
     * @brief Invoke registered callbacks only while the target channel exists.
     * @tparam Event Exact type to publish.
     * @param path Accepted path including the event being delivered.
     * @param event Snapshot borrowed for this invocation.
     */
    template <class Event>
    static void Deliver(const Path& path, const Event& event) {
        if (const auto bus = path->window_.lock()) {
            const auto restore = Activate(path);
            bus->Publish(event);
        }
    }

    /**
     * @brief Posting handle and owner thread for synchronous UI delivery.
     */
    const Common::SequencedTaskRunner runner_;
    const std::thread::id             owner_;

    /**
     * @brief Registry owned by this window and retained during synchronous dispatch only.
     */
    const std::shared_ptr<Subscriber::EventBus> bus_ = std::make_shared<Subscriber::EventBus>();
};

}

#endif
