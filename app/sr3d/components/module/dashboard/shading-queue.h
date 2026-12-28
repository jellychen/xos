/**
 * @file shading-queue.h
 * @brief One serial evaluation queue per dashboard with latest-angle coalescing.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_SHADING_QUEUE_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_SHADING_QUEUE_H

#include "shaded-surface.h"
#include "app/sr3d/event/window.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace XOS::Sr3d::Detail {

/** @brief Completed work owns no window or renderer object. */
struct ShadingReady {
    std::weak_ptr<ShadedSurface> target_;
    int                          angle_;
    NormalFans::Pieces           result_;
    std::uint64_t                gesture_ = 0;
};

/** @brief Keep interactive sliders independent of face count. Never join a thread during drag. */
class ShadingQueue final {
public:

    /** @brief Start the worker lazily on the first dense object. */
    ShadingQueue();
    /** @brief Interrupt pending work before the worker joins. */
    ~ShadingQueue();

    /**
     * @brief Replace queued work for one revision, without reordering unrelated objects.
     * @param target UI-side owner. The worker never dereferences it.
     * @param plan Reusable topology cache, accessed only by the serial worker.
     * @param events Destination document.
     */
    void Submit(
        const std::shared_ptr<ShadedSurface>& target,
        const std::shared_ptr<NormalFans>&    plan,
        const std::weak_ptr<WindowEvents>&    events);

private:

    /** @brief Consume immutable mesh references until the window shuts down. */
    void Run(std::stop_token stop);

    std::mutex                  mutex_;
    std::condition_variable_any wake_;
    using Task = std::pair<std::weak_ptr<ShadedSurface>, std::function<void(std::stop_token)>>;
    std::deque<Task> pending_;
    std::jthread     worker_;
};

}

#endif
