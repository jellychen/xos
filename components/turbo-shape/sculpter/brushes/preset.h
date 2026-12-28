/**
 * @file preset.h
 * @brief Identifies the mesh sculpting presets available to tools and user interfaces.
 */

#ifndef TS_SCULPTER_BRUSHES_PRESET_H
#define TS_SCULPTER_BRUSHES_PRESET_H

#include <cstdint>
#include <span>
#include <string_view>

namespace XOS::TS::Sculpter {

/**
 * @brief Names one built-in brush. Use the display name for serialized selections.
 */
enum class Tool : std::uint8_t {
    /**
     * @brief Accumulate light layers of paint.
     */
    AIRBRUSH,

    /**
     * @brief Bend the loose edge of a cloth patch.
     */
    BEND_BOUNDARY_CLOTH,

    /**
     * @brief Rotate fabric about a local handle.
     */
    BEND_TWIST_CLOTH,

    /**
     * @brief Mix neighboring colors with a firm edge.
     */
    BLEND_HARD,

    /**
     * @brief Mix colors with a rounded soft falloff.
     */
    BLEND_SOFT,

    /**
     * @brief Blend a square color footprint.
     */
    BLEND_SQUARE,

    /**
     * @brief Bulge outward with radial expansion.
     */
    BLOB,

    /**
     * @brief Diffuse vertex colors through the one-ring.
     */
    BLUR,

    /**
     * @brief Bend a rim relative to the interior.
     */
    BOUNDARY,

    /**
     * @brief Build material up to a raised plane.
     */
    CLAY,

    /**
     * @brief Build a flat stroke with a rectangular tip.
     */
    CLAY_STRIPS,

    /**
     * @brief Tilt the clay plane along the stroke.
     */
    CLAY_THUMB,

    /**
     * @brief Pinch and incise the surface.
     */
    CREASE,

    /**
     * @brief Cut a narrow, high-contrast groove.
     */
    CREASE_SHARP,

    /**
     * @brief Refine long edges inside the footprint.
     */
    DENSITY,

    /**
     * @brief Pull cloth with a moving handle.
     */
    DRAG_CLOTH,

    /**
     * @brief Raise or lower along the brush normal.
     */
    DRAW,

    /**
     * @brief Draw a narrow ridge with abrupt falloff.
     */
    DRAW_SHARP,

    /**
     * @brief Apply a regularized elastic pull.
     */
    ELASTIC_GRAB,

    /**
     * @brief Pull and elongate with elastic attenuation.
     */
    ELASTIC_SNAKE_HOOK,

    /**
     * @brief Fade relief toward the reference surface.
     */
    ERASE_DISPLACEMENT,

    /**
     * @brief Change the cloth rest lengths.
     */
    EXPAND_CONTRACT_CLOTH,

    /**
     * @brief Assign the active face group.
     */
    FACE_SET_PAINT,

    /**
     * @brief Raise depressions or deepen them when inverted.
     */
    FILL,

    /**
     * @brief Attract to the area plane or increase contrast.
     */
    FLATTEN,

    /**
     * @brief Translate a frozen stroke footprint.
     */
    GRAB,

    /**
     * @brief Drag a footprint projected along the view normal.
     */
    GRAB_2D,

    /**
     * @brief Move a constrained cloth handle.
     */
    GRAB_CLOTH,

    /**
     * @brief Move cloth parallel to the local tangent plane.
     */
    GRAB_PLANAR_CLOTH,

    /**
     * @brief Perturb a cloth grab with deterministic noise.
     */
    GRAB_RANDOM_CLOTH,

    /**
     * @brief Prefer vertices near the view silhouette.
     */
    GRAB_SILHOUETTE,

    /**
     * @brief Displace fabric along its normals.
     */
    INFLATE_CLOTH,

    /**
     * @brief Expand along local normals.
     */
    INFLATE,

    /**
     * @brief Limit accumulated height relative to the stroke start.
     */
    LAYER,

    /**
     * @brief Paint or remove protection weights.
     */
    MASK,

    /**
     * @brief Push the surface along a tangent.
     */
    NUDGE,

    /**
     * @brief Apply paint mixed with the neighborhood color.
     */
    PAINT_BLEND,

    /**
     * @brief Paint with a hard round tip.
     */
    PAINT_HARD,

    /**
     * @brief Scale hard paint coverage by pressure.
     */
    PAINT_HARD_PRESSURE,

    /**
     * @brief Paint with a soft round tip.
     */
    PAINT_SOFT,

    /**
     * @brief Scale soft paint coverage by pressure.
     */
    PAINT_SOFT_PRESSURE,

    /**
     * @brief Paint with a square tip.
     */
    PAINT_SQUARE,

    /**
     * @brief Gather cloth across the motion axis.
     */
    PINCH_FOLDS_CLOTH,

    /**
     * @brief Gather cloth toward a common point.
     */
    PINCH_POINT_CLOTH,

    /**
     * @brief Pull toward the hit within its tangent plane.
     */
    PINCH,

    /**
     * @brief Raise a flat pedestal.
     */
    PLATEAU,

    /**
     * @brief Bend a patch about a handle behind the hit.
     */
    POSE,

    /**
     * @brief Pull material in the drag direction.
     */
    PULL,

    /**
     * @brief Press fabric below the surface.
     */
    PUSH_CLOTH,

    /**
     * @brief Relax while gathering toward the hit.
     */
    RELAX_PINCH,

    /**
     * @brief Slide parallel to the surface and relax spacing.
     */
    RELAX_SLIDE,

    /**
     * @brief Trim two sides of a crease with separate planes.
     */
    SCRAPE_MULTIPLANE,

    /**
     * @brief Trim peaks or fill when inverted.
     */
    SCRAPE,

    /**
     * @brief Amplify local color contrast.
     */
    SHARPEN,

    /**
     * @brief Transport upstream vertex colors.
     */
    SMEAR,

    /**
     * @brief Transport upstream displacement vectors.
     */
    SMEAR_DISPLACEMENT,

    /**
     * @brief Relax toward neighboring positions.
     */
    SMOOTH,

    /**
     * @brief Stretch and pinch along the stroke path.
     */
    SNAKE_HOOK,

    /**
     * @brief Translate and stretch fabric along a handle.
     */
    STRETCH_MOVE_CLOTH,

    /**
     * @brief Smudge relief in the direction of motion.
     */
    THUMB,

    /**
     * @brief Trim material above a lowered plane.
     */
    TRIM,

    /**
     * @brief Rotate around the brush normal.
     */
    TWIST,

    /**
     * @brief Twist a free fabric edge.
     */
    TWIST_BOUNDARY_CLOTH
};

/**
 * @brief Describes one selectable preset and its underlying tool family.
 */
struct Preset {
    /**
     * @brief Stable identifier within this build.
     */
    Tool tool_;

    /**
     * @brief Human-readable name borrowed from the static catalog.
     */
    std::string_view name_;

    /**
     * @brief Sculpt brush type shared by related presets.
     */
    std::string_view family_;

    /**
     * @brief Starting intensity as a fraction of full pressure.
     */
    double strength_;

    /**
     * @brief Default step in percent of brush radius, and tablet response switches.
     */
    int  spacing_           = 20;
    bool pressure_strength_ = true;
    bool pressure_radius_   = false;
};

/**
 * @brief Lists the built-in presets in display order.
 * @return Immutable catalog valid for the lifetime of the process.
 */
[[nodiscard]] std::span<const Preset> Presets() noexcept;

/**
 * @brief Resolves a display name, ignoring trailing whitespace.
 * @param name Name as displayed in the brush shelf.
 * @return Borrowed static descriptor or null if unknown.
 */
[[nodiscard]] const Preset* FindPreset(std::string_view name) noexcept;

/**
 * @brief Identify brushes that need an established stroke tangent.
 * @param tool Active brush.
 * @return True if an isolated press must not change geometry.
 */
[[nodiscard]] bool RequiresMotion(Tool tool) noexcept;

/**
 * @brief Identify tools whose preview depends on the starting mesh and latest handle.
 * @param tool Active brush.
 * @return True for absolute drags.
 */
[[nodiscard]] bool IsAnchored(Tool tool) noexcept;

}

#endif
