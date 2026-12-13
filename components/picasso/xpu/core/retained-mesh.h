/**
 * @file retained-mesh.h
 * @brief Device-local geometry snapshot for repeated path draws.
 */

#ifndef XOS_PICASSO_XPU_CORE_RETAINED_MESH_H
#define XOS_PICASSO_XPU_CORE_RETAINED_MESH_H

#include "instance.h"
#include "../../geometry/affine.h"
#include "../../geometry/pixel-rect.h"

#include <algorithm>
#include <cmath>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Own a bounded command snapshot and its triangles for one renderer.
 */
struct RetainedMesh {
    /**
     * @brief Complete triangles in the viewport of the owning renderer.
     */
    std::vector<Instance> mesh_;

    /**
     * @brief Independent copy so mutations of the original path invalidate reuse.
     */
    std::vector<PathCommand> commands_;

    /**
     * @brief Translation baked into the original clip coordinates.
     */
    Affine placement_;

    /**
     * @brief Resolved winding convention of the source contours.
     */
    FillRule rule_ = FillRule::WINDING;

    /**
     * @brief Whether the vertices include a coverage ramp.
     */
    bool smooth_ = false;

    /**
     * @brief Whether this mesh uses device pixel coverage knots.
     */
    bool joined_ = false;

    /**
     * @brief Original device hull of an exactly translatable binary mesh, empty otherwise.
     */
    PixelRect movable_{};

    /**
     * @brief Opacity baked into coverage knots for a canvas draw.
     */
    unsigned opacity_ = 255;

    /**
     * @brief Subdivision error used for this mesh in pixels.
     */
    double tolerance_ = 0;

    /**
     * @brief Reject changed geometry, fill rules and fractional coverage phases.
     * @param commands Borrowed commands from the current draw.
     * @param placement Translation without a change of basis.
     * @param rule Resolved fill rule.
     * @param smooth Whether to interpolate coverage.
     * @param tolerance Curve subdivision error in device pixels.
     * @param viewport Current target bounds for checking translated binary coverage.
     * @return True when a translation and color are sufficient for this draw.
     */
    [[nodiscard]] bool Matches(
        std::span<const PathCommand> commands,
        const Affine&                placement,
        FillRule                     rule,
        bool                         smooth,
        double                       tolerance,
        PixelRect                    viewport) const noexcept {
        if (mesh_.empty() || rule_ != rule || smooth_ != smooth || tolerance_ != tolerance ||
            commands_.size() != commands.size()) {
            return false;
        }
        /*
         * Joined binary meshes use device-space truncation and clip-dependent
         * subdivision. Only certified masks can move within the viewport.
         * Smooth meshes can move by whole pixels without shifting their ramps.
         */
        const double dx = placement.tx_ - placement_.tx_;
        const double dy = placement.ty_ - placement_.ty_;
        if (!smooth && joined_ && (dx != 0 || dy != 0) &&
            (movable_.IsEmpty() || movable_.left_ + dx < viewport.left_ ||
             movable_.top_ + dy < viewport.top_ || movable_.right_ + dx > viewport.right_ ||
             movable_.bottom_ + dy > viewport.bottom_)) {
            return false;
        }
        if ((smooth || joined_) && (std::trunc(dx) != dx || std::trunc(dy) != dy)) {
            return false;
        }
        return std::ranges::equal(commands, commands_);
    }
};

}

#endif
