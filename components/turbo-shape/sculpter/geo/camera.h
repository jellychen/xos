/**
 * @file camera.h
 * @brief Viewport coordinates used for projecting sculpt masks.
 */
#ifndef TS_SCULPTER_GEO_CAMERA_H
#define TS_SCULPTER_GEO_CAMERA_H

#include <glm/mat4x4.hpp>

namespace XOS::TS::Sculpter {

/** @brief Normalized projection frozen at pointer-down, including off-center framing. */
struct MaskCamera {
    glm::mat4 clip_{1};
    glm::vec2 size_{1};
    bool      through_ = true;
};
}
#endif
