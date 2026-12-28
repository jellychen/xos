/**
 * @file blend.h
 * @brief Edits the edges of an immutable solid with exact rounds and bevels.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_BLEND_H
#define TS_SOLID_BLEND_BLEND_H

#include "solid/topo/body.h"

namespace XOS::TS::Solid {

/**
 * @brief Normal section of a selected edge.
 */
enum class BlendKind {
    /**
     * @brief Rolling radius.
     */
    ROUND,
    /**
     * @brief Width between the two contact rails of a round.
     */
    CHORD,
    /**
     * @brief Equal setback along both faces.
     */
    CHAMFER,
    /**
     * @brief Distance on the more upward-facing side followed by the other distance.
     */
    DISTANCES,
    /**
     * @brief First distance and the angle in radians between the bevel and that face.
     */
    ANGLE
};

/**
 * @brief Dimensions of one pick. Distances use model units and angles use radians.
 */
struct EdgeBlend {
    /**
     * @brief Edge index in the input shell.
     */
    std::size_t edge_;
    /**
     * @brief Section shape and dimension convention.
     */
    BlendKind kind_;
    /**
     * @brief Radius, chord or first distance, and optional second distance or angle.
     */
    double size_, second_ = 0.;
    /**
     * @brief Use the opposite face first for a two-sided chamfer.
     */
    bool flip_ = false;
};

/**
 * @brief Builds all rounds and bevels on one candidate without modifying the source.
 * @param body Borrowed immutable solid.
 * @param edits Unique edges of this snapshot with individual dimensions.
 * @return An independent closed solid or an invalid handle on failure.
 */
[[nodiscard]] Body BlendEdges(const Body& body, std::span<const EdgeBlend> edits);

/**
 * @brief Bevels selected edges at an equal setback on both sides.
 * @param body Borrowed immutable solid.
 * @param edge Edge index in this snapshot.
 * @param distance Positive distance in model units.
 * @return An independent closed solid or an invalid handle on failure.
 */
[[nodiscard]] Body Chamfer(const Body& body, std::size_t edge, double distance);

/**
 * @brief Bevels selected edges at an equal setback on both sides.
 * @param body Borrowed immutable solid.
 * @param edges Distinct edge indices.
 * @param distance Positive distance in model units.
 * @return An independent closed solid or an invalid handle on failure.
 */
[[nodiscard]] Body Chamfer(const Body& body, std::span<const std::size_t> edges, double distance);

/**
 * @brief Rounds selected edges at a fixed rolling radius.
 * @param body Borrowed immutable solid.
 * @param edge Edge index in this snapshot.
 * @param radius Positive radius in model units.
 * @return An independent closed solid or an invalid handle on failure.
 */
[[nodiscard]] Body Fillet(const Body& body, std::size_t edge, double radius);

/**
 * @brief Rounds selected edges at a fixed rolling radius.
 * @param body Borrowed immutable solid.
 * @param edges Distinct edge indices.
 * @param radius Positive radius in model units.
 * @return An independent closed solid or an invalid handle on failure.
 */
[[nodiscard]] Body Fillet(const Body& body, std::span<const std::size_t> edges, double radius);

/**
 * @brief Rounds selected edges at individual radii in one edit.
 * @details Unequal neighbours require an orthogonal convex corner and two free far ends.
 * @param body Borrowed immutable solid.
 * @param edges Distinct edge indices.
 * @param radii One positive radius per pick in model units.
 * @return An independent closed solid or an invalid handle on failure.
 */
[[nodiscard]] Body
FilletEach(const Body& body, std::span<const std::size_t> edges, std::span<const double> radii);

}

#endif
