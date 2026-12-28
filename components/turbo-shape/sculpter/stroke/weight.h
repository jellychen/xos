/**
 * @file weight.h
 * @brief Weighted vertex in a compact brush stamp.
 */
#ifndef TS_SCULPTER_STROKE_WEIGHT_H
#define TS_SCULPTER_STROKE_WEIGHT_H

#include "surface/vertex.h"
#include <glm/vec3.hpp>

namespace XOS::TS::Sculpter::Detail {

/** @brief Compact input for a round, unmasked Draw stamp without reflections. */
struct DrawHit {
    Surface::Vertex vertex_;
    double          weight_;
    glm::dvec3      normal_;
    double          influence_;
};
}
#endif
