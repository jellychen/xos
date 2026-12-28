/**
 * @file control-paths.h
 * @brief Projected local handle paths shared by rasterization and picking.
 */

#ifndef NXR_RENDERABLE_CONTROL_PATHS_H
#define NXR_RENDERABLE_CONTROL_PATHS_H

#include "transformer.h"

#include <glm/vec2.hpp>

#include <array>

namespace XOS::Nerion {

class Geometry;

namespace Detail {

/**
 * @brief Describe geometry relative to the pivot, so motion and zoom reuse the vertex buffer.
 */
struct ControlPaths {
    /**
     * @brief Projected unit axes in view coordinates with foreshortening but no scale.
     */
    std::array<glm::vec2, 3> axes_{};

    /**
     * @brief Unfiltered projected axes spanning each local quarter arc.
     */
    std::array<std::array<glm::vec2, 2>, 3> rings_{};

    /**
     * @brief Fraction of the handle radius shared by rotation drawing and dragging.
     */
    static constexpr float kRotationRadius = .70f;

    /**
     * @brief Logical radius and physical pixels per logical unit for edge coverage.
     */
    float radius_{100};
    float pixel_ratio_{1};

    /** @brief Keep translation handles outside the optional screen-space pivot symbol. */
    float clearance_{};

    /**
     * @brief Visible family, highlighted operation and captured operation.
     */
    Transformer::Mode mode_{Transformer::Mode::ALL};

    /**
     * @brief Alternate silhouettes for a directed segment or normal slider.
     * The target and true projected midpoint are relative to the segment start.
     */
    bool          segment_{};
    bool          start_visible_{true};
    bool          end_visible_{true};
    bool          haft_{};
    bool          guide_{};
    bool          centered_{};
    bool          depth_drag_{};
    glm::vec2     tip_{};
    glm::vec2     midpoint_{};
    ControlHandle highlight_{};
    ControlHandle active_{};

    /**
     * @brief Rotation feedback in radians and relative scale during a drag.
     */
    float start_angle_{};
    float sweep_{};
    float stretch_{1};

    /**
     * @brief Compare all values that change the immutable vertex stream.
     * @param other Previously submitted handle layout.
     * @return True if only the pivot placement needs updating.
     */
    [[nodiscard]] bool operator==(const ControlPaths& other) const noexcept = default;

    /**
     * @brief Determine whether a rotation arc fits inside its own pick tolerance.
     * @param axis Local rotation axis.
     * @return True if the pointer can only resolve motion along the projected arc.
     */
    [[nodiscard]] bool EdgeOn(int axis) const noexcept;

    /**
     * @brief Hit test paths in the same order as their visible fill and stroke batches.
     * @param point Pointer in logical pixels relative to the pivot.
     * @return Frontmost handle within pointer tolerance, or NONE.
     */
    [[nodiscard]] ControlHandle Pick(glm::vec2 point) const;

    /**
     * @brief Pack every handle and its coverage fringe into one unlit triangle list.
     * @return Immutable shared geometry or null when the selected axes are degenerate.
     */
    [[nodiscard]] std::shared_ptr<const Geometry> Build() const;
};

}
}

#endif
