/**
 * @file ray.h
 * @brief Model-space stroke input independent of window events.
 */
#ifndef TS_SCULPTER_STROKE_RAY_H
#define TS_SCULPTER_STROKE_RAY_H

#include <glm/vec3.hpp>
#include <optional>

namespace XOS::TS::Sculpter {

/** @brief A camera ray and its displacement across one brush radius. */
struct StrokeRay {
    glm::dvec3 origin_{}, direction_{}, offset_{};
    bool       perspective_ = false;
    float      pressure_    = 1.f;
    /** @brief Screen radius in logical pixels. Zero keeps model-space replay independent of DPI. */
    float pixels_ = 0.f;
    /** @brief Unwrapped radians captured before queue compression, absent for ray-only replay. */
    std::optional<double> twist_{};
};
}
#endif
