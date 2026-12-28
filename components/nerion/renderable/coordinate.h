/**
 * @file coordinate.h
 * @brief Camera-adaptive construction planes for a Nerion scene.
 */

#ifndef NXR_RENDERABLE_COORDINATE_H
#define NXR_RENDERABLE_COORDINATE_H

#include "../scene/object-3d.h"

#include <cstdint>

namespace XOS::Nerion {

/**
 * @brief Add an antialiased editor grid with scene.CreateChild<Coordinate>().
 * @details The three planes share the local origin and follow the parent transform.
 * Set visible_ to hide the entire subtree or enabled_ to hide only these guides.
 * Edit colors, widths and plane choices between paints. No geometry rebuild is needed.
 * The XY floor uses decimal world units. SetPlanes(false, true, false) selects a Y-up floor.
 * Use SetOpacity() for the entire guide and grid_alpha_ or axis_alpha_ for individual fades.
 * Guides test scene depth without writing depth, casting shadows or entering reflections.
 */
class Coordinate final : public Object3D {
public:

    /**
     * @brief Start on the XY plane, visible to cameras on every layer.
     */
    Coordinate() noexcept;

    /**
     * @brief Select any combination of construction planes without changing enabled_.
     * @param xy Show the plane perpendicular to local Z.
     * @param xz Show the plane perpendicular to local Y.
     * @param yz Show the plane perpendicular to local X.
     * @return This node for chained style changes.
     */
    Coordinate& SetPlanes(bool xy, bool xz, bool yz) noexcept;

    /**
     * @brief Change the width of the grid and all three axes at once.
     * @details Perspective and orthographic cameras use the same screen-space width.
     * Camera distance and zoom affect the grid interval, never the requested width.
     * @param width Positive width in logical pixels. Zero hides the strokes.
     * @return This node. Each width can subsequently be overridden independently.
     */
    Coordinate& SetLineWidth(float width) noexcept;

    /**
     * @brief Restore the default drawing radius without changing the selected planes or style.
     */
    void Reset() noexcept;

    /**
     * @brief Suspend drawing while retaining the individual plane selections.
     */
    bool enabled_{true};

    /**
     * @brief Independent XY, XZ and YZ plane switches in local coordinates.
     */
    bool xy_{true};
    bool xz_{};
    bool yz_{};

    /**
     * @brief Local radius restored by Reset().
     */
    static constexpr float default_distance_ = 600.0f;

    /**
     * @brief Fade radius around the camera's projected focus, measured in local units.
     */
    float max_distance_{default_distance_};

    /**
     * @brief Expand the fade radius with the visible plane when zooming out.
     * When enabled, max_distance_ is the minimum radius. Spacing stays origin-anchored.
     */
    bool cover_view_{};

    /**
     * @brief Grid and positive/negative axis colors in packed sRGB, written as 0xRRGGBB.
     */
    std::uint32_t grid_color_{0x686868};
    std::uint32_t x_color_{0xff3352};
    std::uint32_t y_color_{0x8bdc00};
    std::uint32_t z_color_{0x2890ff};

    /**
     * @brief Independent grid and axis coverage in [0, 1], multiplied by inherited opacity.
     */
    float grid_alpha_{0.86f};
    float axis_alpha_{0.68f};

    /**
     * @brief Grid and per-axis widths in logical pixels, scaled by the View's raster ratio.
     * @details Nonpositive widths hide that stroke. Visible widths cover 0.1 to 8 raster pixels.
     * Grazing-angle and radial fades modulate opacity independently of these widths.
     */
    float grid_width_{0.9f};
    float x_width_{0.9f};
    float y_width_{0.9f};
    float z_width_{0.9f};
};

}  // namespace XOS::Nerion
#endif
