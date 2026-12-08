/**
 * @file list.h
 * @brief Coordinates non-owning observers on a single execution sequence.
 */

#ifndef COMMON_OBSERVER_LIST_H
#define COMMON_OBSERVER_LIST_H

#include "../functional/scope-exit.h"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <memory>
#include <vector>

namespace XOS::Common {

/**
 * @brief Holds borrowed observers that may register or unregister during notification.
 * @tparam Observer Interface or concrete type receiving notifications.
 * @details Use this list on one sequence. Remove each registration before its observer is
 *          destroyed, and keep the list alive until all notification calls return.
 */
template <class Observer>
class ObserverList final {
public:

    /**
     * @brief Construct an empty observer list.
     */
    ObserverList() = default;

    /**
     * @brief Prevent registrations and an active notification from being copied.
     * @param other Observer list that would otherwise be copied.
     */
    ObserverList(const ObserverList& other) = delete;

    /**
     * @brief Prevent replacing registrations in place.
     * @param other List whose registrations would replace this list.
     * @return This instance.
     */
    ObserverList& operator=(const ObserverList& other) = delete;

    /**
     * @brief Append an observer if it has not already registered.
     * @param observer Borrowed observer that must unregister before destruction.
     * @return True when a new registration was added.
     * @throws std::bad_alloc If registration storage cannot be allocated.
     */
    [[nodiscard]] bool Add(Observer& observer) {
        auto* const address = std::addressof(observer);
        if (std::find(observers_.begin(), observers_.end(), address) != observers_.end()) {
            return false;
        }
        observers_.push_back(address);
        return true;
    }

    /**
     * @brief Unregister an observer, including from an ongoing notification.
     * @param observer Observer to remove.
     * @return True when it was registered.
     */
    [[nodiscard]] bool Remove(Observer& observer) noexcept {
        const auto found =
            std::find(observers_.begin(), observers_.end(), std::addressof(observer));
        if (found == observers_.end()) {
            return false;
        }
        // Keep slot indices stable until the outermost notification has finished.
        if (depth_ != 0) {
            *found = nullptr;
        } else {
            observers_.erase(found);
        }
        return true;
    }

    /**
     * @brief Visit active observers in registration order.
     * @tparam NotifyOne Callable type accepting Observer&.
     * @param notify Function to invoke for each observer in the initial registration range.
     * @details New registrations are visible to later and nested notifications. Removals take
     *          immediate effect in all active notifications.
     * @throws Any exception from the notification callback.
     */
    template <class NotifyOne>
    void Notify(NotifyOne&& notify) {
        // Compact removed slots once the last active traversal releases its index range.
        ++depth_;
        const ScopeExit finish([this]() noexcept {
            if (--depth_ == 0) {
                std::erase(observers_, nullptr);
            }
        });

        // Re-read each slot by index because the previous callback may have grown the vector.
        const auto end = observers_.size();
        for (std::size_t index = 0; index < end; ++index) {
            if (auto* observer = observers_[index]) {
                std::invoke(notify, *observer);
            }
        }
    }

private:

    /**
     * @brief Registration-order slots, with null entries for deferred removal.
     */
    std::vector<Observer*> observers_;

    /**
     * @brief Number of active notification traversals.
     */
    std::size_t depth_ = 0;
};

}  // namespace XOS::Common

#endif  // COMMON_OBSERVER_LIST_H
