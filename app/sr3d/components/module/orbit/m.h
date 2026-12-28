/**
 * @file m.h
 * @brief Present the most recent viewport camera snapshot in the precision panel.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_ORBIT_M_H
#define APP_SR3D_COMPONENTS_MODULE_ORBIT_M_H

#include "app/sr3d/event/camera.h"
#include "app/sr3d/event/window.h"

#include <functional>

namespace XOS::Sr3d::Detail {

/**
 * @brief Send edit requests and mirror accepted changes on the owning UI sequence.
 */
class Orbit final {
public:

    /**
     * @brief Listen for changes even while the panel is closed.
     * @param events Owner of the document channel.
     */
    explicit Orbit(const std::shared_ptr<WindowEvents>& events);

    /**
     * @brief Read the last camera snapshot.
     * @return Borrowed snapshot valid until the next change.
     */
    [[nodiscard]] const OrbitPose& Get() const noexcept {
        return pose_;
    }

    /**
     * @brief Request a camera edit without retaining a renderer or controller.
     * @param edit Panel gesture or action.
     */
    void Send(const CameraEdit& edit) const;

    /**
     * @brief Reflect live camera frames in the transient panel.
     * @param refresh Callback holding only a weak reference to the pad.
     */
    void SetRefresh(std::function<void()> refresh);

private:

    /**
     * @brief Update the open panel after its mirror receives an accepted pose.
     */
    std::function<void()> refresh_;

    /**
     * @brief Read-only mirror, independent for each window.
     */
    OrbitPose pose_;
    /**
     * @brief Weak route allows detached popup controls to expire after window teardown.
     */
    std::weak_ptr<WindowEvents> events_;
    /**
     * @brief Unsubscribe before the snapshot is destroyed.
     */
    Subscriber::Subscription changed_;
};

}

#endif
