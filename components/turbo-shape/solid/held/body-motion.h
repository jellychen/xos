/**
 * @file body-motion.h
 * @brief Applies the ordered frame, scale and mirror operations of a boundary transform.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_BODY_MOTION_H
#define TS_SOLID_HELD_BODY_MOTION_H

#include "solid/topo/body.h"

#include <array>

namespace XOS::TS::Solid::Detail {

/**
 * @brief One reference placement, with optional reflection in its local XY plane.
 */
struct MotionStep {
    /**
     * @brief Unit frame with positive orientation.
     */
    glm::dmat3 frame_{1.};
    /**
     * @brief Positive scale factors applied before rotation.
     */
    glm::dvec3 scale_{1.};
    /**
     * @brief Displacement applied before reflection.
     */
    glm::dvec3 shift_{};
    /**
     * @brief Whether the frame needs a handedness correction.
     */
    bool mirror_ = false;
    /**
     * @brief Whether the reference skips this rotation, scale and displacement.
     */
    bool identity_ = true;

    /**
     * @brief Builds a normalized reference frame.
     * @param axes Source axes.
     * @param factors Singular values or unit scales.
     * @param offset Displacement.
     * @return True when all three directions are resolved.
     */
    [[nodiscard]] bool Set(glm::dmat3 axes, glm::dvec3 factors, glm::dvec3 offset) noexcept;

    /**
     * @brief Maps one vertex or direction.
     * @param p Source coordinates.
     * @param direction Whether to omit displacement.
     * @return Mapped coordinates.
     */
    [[nodiscard]] glm::dvec3 Apply(glm::dvec3 p, bool direction = false) const noexcept;

    /**
     * @brief Applies this frame and its optional reflection to weighted controls.
     * @param controls Spline data updated in place.
     */
    void MapControls(std::span<glm::dvec4> controls) const noexcept;
};

/**
 * @brief Stack-resident decomposition shared by vertices, curves and surfaces.
 */
class BodyMotion {
public:

    /**
     * @brief Constructs the reference sequence for a finite invertible affine map.
     * @param matrix Column-major world placement.
     * @return Sequence or no value for degenerate frames.
     */
    [[nodiscard]] static std::optional<BodyMotion> Create(const glm::dmat4& matrix) noexcept;

    /**
     * @brief Tests for a skipped edit.
     * @return True when every stage leaves the model unchanged.
     */
    [[nodiscard]] bool IsIdentity() const noexcept;

    /**
     * @brief Tests whether all face loops must change winding.
     * @return True for a single reflection.
     */
    [[nodiscard]] bool Reversed() const noexcept;

    /**
     * @brief Maps the vertex table and updates the model zone at each scale stage.
     * @param vertices Input and output positions.
     * @param zone Reference distance tolerance.
     * @return False if any intermediate coordinate is nonfinite.
     */
    [[nodiscard]] bool Place(std::span<glm::dvec3> vertices, double& zone) const noexcept;

    /**
     * @brief Maps the origin and two vectors of a planar support.
     * @param plane Input frame.
     * @return Transformed frame.
     */
    [[nodiscard]] PlaneForm Plane(PlaneForm plane) const noexcept;

    /**
     * @brief Rebuilds a trimmed shell from transformed support data.
     * @param source Original immutable body.
     * @param vertices Already placed vertices in source order.
     * @return Verified result or an invalid handle.
     */
    [[nodiscard]] Body Patches(const Body& source, std::span<const glm::dvec3> vertices) const;

    /**
     * @brief Exposes individual stages for surfaces rebuilt immediately after reflection.
     * @return Ordered placement stages including the optional final translation.
     */
    [[nodiscard]] std::span<const MotionStep> Steps() const noexcept;

    /**
     * @brief Transforms homogeneous spline data in the reference order.
     * @param controls Weighted points updated in place.
     */
    void MapControls(std::span<glm::dvec4> controls) const noexcept;

private:

    /**
     * @brief Places a single plane or tensor support.
     * @param source Checked native surface.
     * @return Mapped support or invalid surface.
     */
    [[nodiscard]] Surface Patch(const Surface& source) const;

    /**
     * @brief Two decomposition stages and a possible final translation.
     */
    std::array<MotionStep, 3> steps_{};
};

}

#endif
