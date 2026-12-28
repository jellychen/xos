/**
 * @file shading-queue.cc
 * @brief Cancel obsolete revisions and hand complete batches to the window event sequence.
 */

#include "shading-queue.h"

#include <algorithm>
#include <chrono>
#include <iostream>

namespace XOS::Sr3d::Detail {

/** @brief The worker is the last member, so its join precedes destruction of queue storage. */
ShadingQueue::ShadingQueue() : worker_([this](std::stop_token stop) { Run(stop); }) {
}

/** @brief Wake the condition variable and cancel any unfinished geometry before joining. */
ShadingQueue::~ShadingQueue() {
    worker_.request_stop();
    wake_.notify_all();
}

/** @brief Do not hold the queue lock while computing or posting results. */
void ShadingQueue::Run(std::stop_token stop) {
    while (!stop.stop_requested()) {
        Task task;
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock, stop, [this] { return !pending_.empty(); });
            if (stop.stop_requested()) {
                break;
            }
            task = std::move(pending_.front());
            pending_.pop_front();
        }
        if (!task.first.expired()) {
            try {
                task.second(stop);
            } catch (const std::exception& e) {
                std::cerr << "Shading evaluation failed: " << e.what() << '\n';
            }
        }
    }
}

/** @brief Coalesce pointer samples and keep the same angular cache across queued revisions. */
void ShadingQueue::Submit(
    const std::shared_ptr<ShadedSurface>& target,
    const std::shared_ptr<NormalFans>&    plan,
    const std::weak_ptr<WindowEvents>&    events) {
    auto run = WindowEvents::Continue([weak    = std::weak_ptr(target),
                                       angle   = target->Requested(),
                                       gesture = target->Gesture(),
                                       token   = target->Token(),
                                       plan,
                                       events](std::stop_token stop) {
        std::stop_source         cancel;
        const std::stop_callback revision(token, [&] { cancel.request_stop(); });
        const std::stop_callback shutdown(stop, [&] { cancel.request_stop(); });
        auto                     result = plan->Evaluate(angle, cancel.get_token());
        if (result.empty() || cancel.stop_requested()) {
            return;
        }
        ShadingReady ready{weak, angle, std::move(result), gesture};
        while (!cancel.stop_requested()) {
            if (const auto bus = events.lock(); !bus || bus->TryPost(ready)) {
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
    });
    {
        const std::lock_guard lock(mutex_);
        std::erase_if(pending_, [](const auto& job) { return job.first.expired(); });
        for (auto& [owner, task] : pending_) {
            if (!owner.owner_before(target) && !target.owner_before(owner)) {
                task = std::move(run);
                return;
            }
        }
        pending_.emplace_back(target, std::move(run));
    }
    wake_.notify_one();
}

}
