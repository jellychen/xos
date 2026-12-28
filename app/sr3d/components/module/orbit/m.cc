/**
 * @file m.cc
 * @brief Connect precision panel controls to the viewport's camera events.
 */

#include "m.h"

#include <utility>

namespace XOS::Sr3d::Detail {

/**
 * @brief Retain the latest pose for the next panel presentation.
 * @param events Shared window-local channel.
 */
Orbit::Orbit(const std::shared_ptr<WindowEvents>& events) : events_(events) {
    changed_ = events->Subscribe<CameraChanged>([this](const CameraChanged& change) {
        pose_ = change.Read();
        if (refresh_) {
            refresh_();
        }
    });
}

/**
 * @brief Install the weak panel update hook for the current presentation.
 * @param refresh Handler invoked after a snapshot is accepted.
 */
void Orbit::SetRefresh(std::function<void()> refresh) {
    refresh_ = std::move(refresh);
}

/**
 * @brief Hand the request to the live viewport only.
 * @param edit One precision control input.
 */
void Orbit::Send(const CameraEdit& edit) const {
    if (const auto channel = events_.lock()) {
        channel->Publish(edit);
    }
}

}
