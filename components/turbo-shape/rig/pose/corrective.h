/**
 * @file corrective.h
 * @brief Stores a single pose-space corrective on an animation driver.
 */

#ifndef TS_RIG_POSE_CORRECTIVE_H
#define TS_RIG_POSE_CORRECTIVE_H

#include <memory>
#include <vector>

#include <glm/gtc/quaternion.hpp>

namespace XOS::TS::Rig::Detail {

/**
 * @brief Local offsets in the driver frame, transported with the bone when active.
 */
struct Corrective {
    /**
     * @brief Peak orientation and width of the smooth angular falloff, in radians.
     */
    glm::dquat rotation_{1, 0, 0, 0};
    double     radius_ = 0;

    /**
     * @brief Shared immutable offsets in logical vertex order, null when disabled.
     */
    std::shared_ptr<const std::vector<glm::dvec3>> offsets_;
};

}

#endif
