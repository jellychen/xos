/**
 * @file basic.h
 * @brief Unlit material with a uniform tint, optional color texture, and blend settings.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_BASIC_H
#define NXR_RENDER_SCENE_MATERIAL_BASIC_H

#include "../../core/color.h"
#include "clipping.h"
#include "basic-options.h"
#include "blend-mode.h"
#include "custom-blend.h"
#include "depth-function.h"
#include "side.h"
#include "../texture.h"

#include <any>
#include <optional>

namespace XOS::Nerion {

/**
 * @brief Set the tint, texture, and opacity before assigning the material to a Mesh.
 * @details Set opacity_ to 0.5f to render at half opacity. Set transparent_ for authored alpha
 * at full opacity, for example when a color texture contains translucent pixels.
 */
struct MeshBasicMaterial {
    /**
     * @brief Linear tint multiplied by the texture sample.
     */
    Color color_{1, 1, 1, 1};

    /**
     * @brief Optional color map. An empty map samples white.
     */
    std::shared_ptr<const Texture> map_;

    /**
     * @brief Uniform opacity in [0, 1]. Below one automatically enables alpha blending.
     */
    float opacity_{1.0f};

    /**
     * @brief Use tint and texture alpha for blending even when uniform opacity is one.
     */
    bool transparent_{};

    /**
     * @brief Coverage and face settings used when this material selects unlit shading.
     */
    MeshBasicOptions unlit_{};

    /**
     * @brief Apply the Scene's fog to the shaded surface before blending its opacity.
     */
    bool fog_{true};

    /**
     * @brief Render each triangle edge as a one-pixel segment, including in the shadow pass.
     * @details Change this on a mesh to switch between solid and wireframe with the same geometry.
     */
    bool wireframe_{};

    /**
     * @brief Test scene depth before drawing. False also prevents writing scene depth.
     * @details Set render_order_ on the mesh to draw an overlay late in its render queue.
     */
    bool depth_test_{true};

    /**
     * @brief Explicitly control depth writes while depth_test_ is enabled.
     * @details An empty override keeps the material's default, including the independent
     * settings on depth, shadow, and sprite materials.
     */
    std::optional<bool> depth_write_override_{};

    /**
     * @brief Draw both faces of a blended double-sided mesh in one native command.
     * @details Leave false to blend back faces before front faces. Set true on flat geometry
     * such as vegetation cards, where the second command would produce no visual gain.
     */
    bool force_single_pass_{};

    /**
     * @brief Override which geometric faces the color pass draws.
     * @details Assign MaterialSide::BACK to view a shell from its interior. Reset the optional
     * to use the double-sided policy of the selected material or imported asset.
     */
    std::optional<MaterialSide> side_{};

    /**
     * @brief Override which faces cast into the light's depth atlas.
     * @details By default a single-sided material casts from the opposite face.
     */
    std::optional<MaterialSide> shadow_side_{};

    /**
     * @brief Choose the fixed-function operation used after shading the fragment.
     * @details Additive, subtractive and multiply surfaces are sorted after opaque geometry.
     * NONE disables destination blending while preserving the material's coverage and depth policy.
     */
    MaterialBlendMode blending_{MaterialBlendMode::NORMAL};

    /**
     * @brief Camera depth comparison used when depth_test_ is enabled.
     * @details ALWAYS permits a fragment to write depth. Disabling depth_test_ suppresses writes.
     */
    DepthFunction depth_func_{DepthFunction::LESS_EQUAL};

    /**
     * @brief Allow camera draws to update the target's red, green, blue and alpha channels.
     * @details Set false on an early draw with depth writing enabled to occlude later draws
     * without changing existing color. Depth testing, alpha cutouts and shadows remain active.
     */
    bool color_write_{true};

    /**
     * @brief Enable depth adjustment for filled polygons before depth testing and writing.
     * @details Set true and set polygon_offset_units_ to -1 to bring a coplanar decal forward.
     */
    bool polygon_offset_{};

    /**
     * @brief Scale the maximum screen-space depth slope when polygon_offset_ is enabled.
     */
    float polygon_offset_factor_{};

    /**
     * @brief Constant offset in native depth-resolution units when polygon_offset_ is enabled.
     */
    float polygon_offset_units_{};

    /**
     * @brief Blend state used when blending_ is MaterialBlendMode::CUSTOM.
     */
    MaterialCustomBlend custom_blend_{};
    /**
     * @brief Optional world-space clipping for this material.
     */
    MaterialClipping clipping_{};

    /**
     * @brief Smooth alpha tests and clipping through the View's multisample coverage.
     * @details Enable MSAA on the Scene or SceneView for fractional sample coverage.
     */
    bool alpha_to_coverage_{};

    /**
     * @brief Use hashed alpha rejection in the forward pass for triangle mesh surfaces.
     * @details Set alpha_hash_ and opacity_ on basic, PBR, classic or Matcap meshes to
     *          produce a stochastic cutout. With opaque blending the fragments write depth.
     *          TAA can accumulate the coverage as the camera samples move.
     */
    bool alpha_hash_{};

    /**
     * @brief Allow the Scene's camera material to replace this surface during rendering.
     * @details Set false to keep a material visible during a scene-wide inspection pass.
     */
    bool allow_override_{true};

    /**
     * @brief Submit this material in the camera and shadow passes when the object is visible.
     * @details Set false to hide a single material slot without affecting its neighboring groups.
     */
    bool visible_{true};

    /**
     * @brief Optional application data. Starts empty and is ignored by the renderer.
     * @details Assign a copyable value and read it with std::any_cast<T>(&user_data_).
     */
    std::any user_data_{};

    /**
     * @brief Capture the renderable settings without retaining application data.
     * @return Independent frame settings with an empty user payload.
     */
    [[nodiscard]] MeshBasicMaterial CopyRenderState() const {
        return {
            .color_                 = color_,
            .map_                   = map_,
            .opacity_               = opacity_,
            .transparent_           = transparent_,
            .unlit_                 = unlit_,
            .fog_                   = fog_,
            .wireframe_             = wireframe_,
            .depth_test_            = depth_test_,
            .depth_write_override_  = depth_write_override_,
            .force_single_pass_     = force_single_pass_,
            .side_                  = side_,
            .shadow_side_           = shadow_side_,
            .blending_              = blending_,
            .depth_func_            = depth_func_,
            .color_write_           = color_write_,
            .polygon_offset_        = polygon_offset_,
            .polygon_offset_factor_ = polygon_offset_factor_,
            .polygon_offset_units_  = polygon_offset_units_,
            .custom_blend_          = custom_blend_,
            .clipping_              = clipping_,
            .alpha_to_coverage_     = alpha_to_coverage_,
            .alpha_hash_            = alpha_hash_,
            .allow_override_        = allow_override_,
            .visible_               = visible_,
        };
    }
};

}  // namespace XOS::Nerion
#endif
