/**
 * @file face-arrangement.h
 * @brief Splits an intersected face into oriented regions bounded by shared segments.
 */

#ifndef TS_BOOLEAN_FACE_ARRANGEMENT_H
#define TS_BOOLEAN_FACE_ARRANGEMENT_H

#include "face-cuts.h"

#include <functional>

namespace XOS::TS::Detail {

/**
 * @brief Receives a ring, its side classification and isolated contacts strictly inside it.
 */
using EmitLoop = std::function<void(std::span<const glm::dvec3>, int, std::span<const glm::dvec3>)>;

/**
 * @brief Splits a polygon along the proposed internal edge.
 * @param mesh Read-only surface mesh.
 * @param face Face to process.
 * @param other Instance to copy or compare.
 * @param cuts Cuts.
 * @param emit Emit.
 */
void DivideFace(
    const FaceIndex&         mesh,
    unsigned                 face,
    const FaceIndex&         other,
    std::span<const FaceCut> cuts,
    const EmitLoop&          emit);

}

#endif
