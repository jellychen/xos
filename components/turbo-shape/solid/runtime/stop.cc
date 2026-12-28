/**
 * @file stop.cc
 * @brief Links job cancellation through weak references in registration order.
 * @details C++20 adaptation of SolidCraft stop. See solid/NOTICE.
 */

#include "stop.h"

#include <algorithm>
#include <mutex>

namespace XOS::TS::Solid {

/**
 * @brief A job owns its flag and keeps only weak references to its descendants.
 */
struct Stop::State {
    /**
     * @brief The signal is shared with kernel work. The mutex protects only the child list.
     */
    CancelToken                       cancel_;
    std::mutex                        mutex_;
    std::vector<std::weak_ptr<State>> children_;

    /**
     * @brief Removes expired links when a new dependent is attached.
     * @param child Fresh job that must stop with this one.
     */
    void Link(const std::shared_ptr<State>& child) {
        std::lock_guard guard(mutex_);
        std::erase_if(children_, [](const auto& link) { return link.expired(); });
        children_.push_back(child);
    }

    /**
     * @brief Pins live children under the lock and releases it before notifying descendants.
     */
    void Request() {
        cancel_.Cancel();
        std::vector<std::shared_ptr<State>> live;
        {
            std::lock_guard guard(mutex_);
            live.reserve(children_.size());
            for (const auto& link : children_) {
                if (auto child = link.lock()) {
                    live.push_back(std::move(child));
                }
            }
        }
        for (const auto& child : live) {
            child->Request();
        }
    }
};

/**
 * @brief Allocates one independent job.
 */
Stop::Stop() : state_(std::make_shared<State>()) {
}

/**
 * @brief Stops dependent jobs as well as this job's own work.
 */
void Stop::Request() const {
    state_->Request();
}

/**
 * @brief Queries the current stop state.
 * @return True on cancellation.
 */
bool Stop::IsStopped() const noexcept {
    return state_->cancel_.IsCancelled();
}

/**
 * @brief Shares the active kernel signal without polling it.
 * @return Token for direct kernel calls.
 */
CancelToken Stop::Token() const noexcept {
    return state_->cancel_;
}

/**
 * @brief Registers both parent links before checking either stop flag.
 * @param inner Entering job.
 * @return Active job for the nested scope.
 */
Stop Stop::Join(const Stop& inner) const {
    if (state_ == inner.state_) {
        return inner;
    }
    Stop child;
    state_->Link(child.state_);
    inner.state_->Link(child.state_);
    /*
     * A cancellation racing registration is observed here or by the registered link.
     */
    if (IsStopped() || inner.IsStopped()) {
        child.Request();
    }
    return child;
}

}
