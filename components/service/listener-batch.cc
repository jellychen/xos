/**
 * @file listener-batch.cc
 * @brief Starts a group of listeners with rollback on startup failure.
 */

#include "service.h"

#ifdef XOS_SERVICE_NATIVE
#include "event-loop-impl.h"

#include "common/functional/scope-exit.h"
#endif

namespace XOS::Service {

#ifdef XOS_SERVICE_NATIVE
/**
 * @brief Track listeners as they open and validate the result of each startup callback.
 * @param starters One startup callback per listener.
 * @return The registered listeners or the index and error of the first failed callback.
 */
ListenBatchResult EventLoop::Impl::ListenAll(std::initializer_list<ListenerStarter> starters) {
    if (dispatching_ || startup_batch_) {
        return {{}, 0, std::make_error_code(std::errc::device_or_resource_busy)};
    }
    if (starters.size() != 0 && start_error_) {
        return {{}, 0, start_error_};
    }
    ListenBatchResult batch;
    batch.listeners_.reserve(starters.size());
    startup_batch_ = &batch.listeners_;
    Common::ScopeExit rollback([&]() noexcept {
        startup_batch_ = nullptr;
        for (auto listener = batch.listeners_.rbegin(); listener != batch.listeners_.rend();
             ++listener) {
            Close(listener->id_);
        }
    });
    std::size_t index = 0;
    for (const auto& start : starters) {
        const auto result = start ? start() : ListenResult{};
        if (!result || !Owns(result) || batch.listeners_.size() != index + 1 ||
            batch.listeners_.back().id_ != result.id_) {
            const auto error = result.error_ ? result.error_
                                             : std::make_error_code(std::errc::invalid_argument);
            return {{}, index, error};
        }
        ++index;
    }
    startup_batch_ = nullptr;
    rollback.Release();
    return batch;
}
#endif

/**
 * @brief Start a group on the calling thread and retire the group on failure.
 * @param starters One new listener per callback, in requested order.
 * @return The group on success or the index and error of the failed callback.
 */
ListenBatchResult EventLoop::ListenAll(std::initializer_list<ListenerStarter> starters) {
#ifdef XOS_SERVICE_NATIVE
    return impl_->ListenAll(starters);
#else
    if (starters.size() == 0) {
        return {};
    }
    return {{}, 0, std::make_error_code(std::errc::operation_not_supported)};
#endif
}

/**
 * @brief Close a listener only through a valid result owned by this loop.
 * @param listener Result from the original Listen call.
 * @return True when the listener was removed.
 */
bool EventLoop::Close(const ListenResult& listener) noexcept {
#ifdef XOS_SERVICE_NATIVE
    return listener && impl_->Owns(listener) && Close(listener.id_);
#else
    static_cast<void>(listener);
    return false;
#endif
}

}  // namespace XOS::Service
