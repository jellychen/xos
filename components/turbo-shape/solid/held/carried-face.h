/**
 * @file carried-face.h
 * @brief Measures a straight concave edge on a planar held body.
 * @details C++20 adaptation of SolidCraft carried_face and carry_on. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_CARRIED_FACE_H
#define TS_SOLID_HELD_CARRIED_FACE_H

#include "solid/blend/blend.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Keeps the original side assignment when extending a bevel past a support's trim.
 */
struct CarriedFace {
    /**
     * @brief Selected source edge and side law resolved before any topology change.
     */
    EdgeBlend edit_;

    /**
     * @brief Support identifiers in directed use order and their outward unit normals.
     */
    glm::uvec2 faces_;
    glm::dvec3 normals_[2];

    /**
     * @brief Position and direction of the original generator.
     */
    glm::dvec3 origin_, along_;

    /**
     * @brief Generator length and stock diagonal.
     */
    double length_, size_;

    /**
     * @brief Reads the fixed first face, preserving the swept edge orientation for tied sides.
     * @param body Source solid.
     * @param pick Model-space selection.
     * @param law Requested dimension convention and face preference.
     * @return A planar concave edge, absent for unsupported geometry or an invalid pick.
     */
    [[nodiscard]] static std::optional<CarriedFace>
    Read(const Body& body, glm::dvec3 pick, EdgeBlend law);

    /**
     * @brief Carries and clips a straight section between two compatible end planes.
     * @param body Stock used to resolve this edge.
     * @return Rebuilt shell or an empty handle when the rim needs a complete Boolean.
     */
    [[nodiscard]] Body Section(const Body& body) const;

    /**
     * @brief Extends one support, bevels the extended stock and recovers only the bounded fill.
     * @param body Stock used to resolve this edge.
     * @param side Index of the support to carry.
     * @return Closed body after trimming the added material, or an empty handle.
     */
    [[nodiscard]] Body Extend(const Body& body, unsigned side) const;
};

}

#endif
