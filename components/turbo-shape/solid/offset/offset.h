/**
 * @file offset.h
 * @brief Edits face supports, hollows solids and thickens sheets.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_OFFSET_OFFSET_H
#define TS_SOLID_OFFSET_OFFSET_H

#include "solid/topo/body.h"
#include "solid/topo/circular-sheet.h"

namespace XOS::TS::Solid {

/**
 * @brief Offsets supports and intersects their neighbors without changing planar incidence.
 * @details On native round solids either half of a wall selects its full circumference.
 * On rectangular stock with one quarter roll, only one axial cap can move at a time.
 * @param body Immutable input solid.
 * @param faces Unique face indices in this snapshot.
 * @param distance Signed outward distance in model units.
 * @return An independent solid or an invalid body on refusal.
 */
[[nodiscard]] Body
OffsetFaces(const Body& body, std::span<const std::size_t> faces, double distance);

/**
 * @brief Rotates a supporting plane and translates it in world coordinates.
 * @param body Immutable input solid.
 * @param face Face index in this snapshot.
 * @param translate Translation applied after rotation.
 * @param origin Point on the rotation axis.
 * @param axis Direction of positive rotation.
 * @param angle Rotation in radians.
 * @return The original on invariant support, an edited solid or an invalid body.
 */
[[nodiscard]] Body TransformFace(
    const Body& body,
    std::size_t face,
    glm::dvec3  translate,
    glm::dvec3  origin,
    glm::dvec3  axis,
    double      angle);

/**
 * @brief Tilts walls inward along a pull direction while preserving their neutral sections.
 * @param body Immutable input solid.
 * @param faces Unique face indices in this snapshot.
 * @param origin Point on the neutral plane.
 * @param normal Neutral plane normal.
 * @param pull Direction of withdrawal.
 * @param angle Signed draft in radians.
 * @return An independent solid or an invalid body on refusal.
 */
[[nodiscard]] Body Draft(
    const Body&                  body,
    std::span<const std::size_t> faces,
    glm::dvec3                   origin,
    glm::dvec3                   normal,
    glm::dvec3                   pull,
    double                       angle);

/**
 * @brief Builds a single connected wall with openings on the original supports.
 * @param body Immutable input solid.
 * @param open Unique indices of faces to open. At least one opening is required.
 * @param thickness Signed thickness along the outward normal.
 * @return An independent solid or an invalid body on refusal.
 */
[[nodiscard]] Body Shell(const Body& body, std::span<const std::size_t> open, double thickness);

/**
 * @brief Thickens a planar region with its interior loops.
 * @param sheet Planar sheet in its local frame.
 * @param thickness Signed thickness along the outward normal.
 * @param symmetric Center the wall on the input plane.
 * @return An independent solid or an invalid body on refusal.
 */
[[nodiscard]] Body Thicken(const Region& sheet, double thickness, bool symmetric = false);

/**
 * @brief Thickens a planar disk or annulus.
 * @param sheet Planar sheet in its local frame.
 * @param thickness Signed thickness along the outward normal.
 * @param symmetric Center the wall on the input plane.
 * @return An independent solid or an invalid body on refusal.
 */
[[nodiscard]] Body Thicken(const CircularSheet& sheet, double thickness, bool symmetric = false);

}

#endif
