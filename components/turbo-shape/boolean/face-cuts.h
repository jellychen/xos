/**
 * @file face-cuts.h
 * @brief Finite intersection segments for the two incident face arrangements.
 */

#ifndef TS_BOOLEAN_FACE_CUTS_H
#define TS_BOOLEAN_FACE_CUTS_H

#include "face-index.h"

#include <unordered_map>

namespace XOS::TS::Detail {

/**
 * @brief Face cut for boundary representation booleans.
 */
struct FaceCut {
    /**
     * @brief First.
     */
    glm::dvec3 first_;

    /**
     * @brief Second.
     */
    glm::dvec3 second_;

    /**
     * @brief Normal direction in model space.
     */
    glm::dvec3 normal_{0};
};

using Cuts = std::unordered_map<unsigned, std::vector<FaceCut>>;

/**
 * @brief Finds intersections between the supplied geometric elements.
 * @param a First operand.
 * @param b Second operand.
 * @param left Left.
 * @param right Right.
 */
void Intersections(const FaceIndex& a, const FaceIndex& b, Cuts& left, Cuts& right);

}

#endif
