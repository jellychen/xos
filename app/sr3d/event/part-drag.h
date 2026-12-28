/**
 * @file part-drag.h
 * @brief Capture a pivot-relative deformation in the original mesh's local frame.
 */
#ifndef APP_SR3D_EVENT_PART_DRAG_H
#define APP_SR3D_EVENT_PART_DRAG_H

#include "transform.h"
#include "app/sr3d/model/topology.h"
#include <glm/mat4x4.hpp>
#include <optional>

namespace XOS::Sr3d::Detail {

/** @brief Every motion references the same control points, independent of preview latency. */
struct PartDrag {
    int                                               object_;
    TransformChanged::Phase                           phase_;
    std::shared_ptr<const Cage>                       source_;
    std::shared_ptr<const std::vector<std::uint32_t>> vertices_;
    glm::mat4                                         delta_{1};
    /** @brief Signed local millimeters for topology tools instead of an affine change. */
    std::optional<float> amount_{};
    bool                 individual_{};
};

}
#endif
