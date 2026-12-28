/**
 * @file c.cc
 * @brief Present the precision panel independently of the viewport controller.
 */

#include "c.h"
#include "v.h"
#include "app/sr3d/event/navigation.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Listen for a panel toggle only when free navigation is available.
 * @param events Window-local channel shared by the presentation.
 * @param surface Persistent popup host that outlives this controller.
 */
OrbitController::OrbitController(
    const std::shared_ptr<WindowEvents>& events,
    UI::ElementGroup&                    surface)
    : orbit_(std::make_shared<Orbit>(events)) {
    policy_   = events->Subscribe<NavigationChanged>([this](const NavigationChanged& policy) {
        enabled_ = policy.enabled_;
        animate_ = policy.animate_;
    });
    commands_ = ListenActions(*events, [this, &surface](Command command, int) {
        if (enabled_ && command == Command::ORBIT) {
            ShowOrbit(surface, orbit_, animate_);
        }
    });
}

}
