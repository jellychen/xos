/**
 * @file listener-list.h
 * @brief Keeps the registered listeners and a shared dispatch snapshot for one event type.
 */

#ifndef XOS_SUBSCRIBER_LISTENER_LIST_H
#define XOS_SUBSCRIBER_LISTENER_LIST_H

#include <memory>
#include <utility>
#include <vector>

namespace XOS::Subscriber::Detail {

struct Listener;

/**
 * @brief Owns one event type's listeners through registration and dispatch.
 * @details The bus mutex protects all fields. Mutations invalidate the snapshot and release
 *          it after dropping the mutex. An in-flight publisher can retain an older snapshot.
 */
struct ListenerList {
    /**
     * @brief Ordered entries borrowed through an immutable snapshot during dispatch.
     */
    using Entries = std::vector<std::shared_ptr<Listener>>;

    /**
     * @brief Sole listener, stored without allocating a separate entries buffer.
     */
    std::shared_ptr<Listener> single_;

    /**
     * @brief Authoritative ordered list while the type has two or more listeners.
     */
    Entries entries_;

    /**
     * @brief Reusable copy made when successive publishes see the same registrations.
     */
    std::shared_ptr<const Entries> snapshot_{};

    /**
     * @brief Whether a publish has already observed the current multi-listener list.
     */
    bool observed_ = false;

    /**
     * @brief Append a registration, promoting the inline slot to a list if needed.
     * @param listener New listener pinned by the caller.
     * @throws std::bad_alloc If the multi-listener buffer needs to grow.
     */
    void Append(const std::shared_ptr<Listener>& listener) {
        if (single_) {
            // Reserve before moving the first listener so allocation failure leaves it intact.
            entries_.reserve(2);
            entries_.push_back(std::move(single_));
            entries_.push_back(listener);
        } else if (entries_.empty()) {
            single_ = listener;
        } else {
            entries_.push_back(listener);
        }
    }

    /**
     * @brief Remove a registration and restore the inline slot when one listener remains.
     * @param listener Registration known to be in this list and retained by the caller.
     * @return True if this removal left the list empty.
     */
    [[nodiscard]] bool Remove(const std::shared_ptr<Listener>& listener) noexcept {
        if (single_) {
            single_.reset();
            return true;
        }

        // Scopes that own temporary subscriptions usually release the newest listener first.
        if (entries_.back() == listener) {
            entries_.pop_back();
        } else {
            std::erase(entries_, listener);
        }
        if (entries_.size() == 1) {
            single_ = std::move(entries_.front());
            entries_.clear();
        }
        return false;
    }
};

}  // namespace XOS::Subscriber::Detail

#endif  // XOS_SUBSCRIBER_LISTENER_LIST_H
