/**
 * @file pipeline-key.h
 * @brief Encode only native fixed-function state and shader choices in a pipeline identity.
 */

#ifndef NXR_ADAPTER_D3D12_PIPELINE_KEY_H
#define NXR_ADAPTER_D3D12_PIPELINE_KEY_H

#include "graphics.h"
#include "blend-state.h"
#include "pipeline-id.h"
#include "../../../scene/material/side.h"
#include "../../../scene/material/depth-function.h"

#include <bit>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Select the native vertex and fragment entry points associated with a pass.
 */
enum class Program : unsigned {
    /**
     * @brief Untextured triangle mesh with optional vertex colors.
     */
    MESH,

    /**
     * @brief Batched CanvasView rectangle instances.
     */
    CANVAS,

    /**
     * @brief Premultiplied View composition with color and opacity filters.
     */
    COMPOSITE,

    /**
     * @brief Tone mapping and display transfer.
     */
    OUTPUT,

    /**
     * @brief Fullscreen luminance-based anti-aliasing.
     */
    FXAA,

    /**
     * @brief Unlit triangle mesh sampling a material base-color map.
     */
    MAPPED,

    /**
     * @brief Forward-lit Standard, Phong or Lambert without a base map.
     */
    LIT,

    /**
     * @brief Forward-lit Standard, Phong or Lambert with a base map.
     */
    LIT_MAPPED,

    /**
     * @brief Prefiltered environment drawn as the View's background.
     */
    SKY,

    /**
     * @brief Opaque depth-only shadow caster.
     */
    SHADOW,

    /**
     * @brief Alpha-tested depth-only shadow caster.
     */
    SHADOW_MASK,

    /**
     * @brief Filter one mip of the optical backdrop on the GPU.
     */
    DOWNSAMPLE,

    /**
     * @brief Depth-only shadow raster with local clipping and no alpha map.
     */
    SHADOW_CLIP,

    /**
     * @brief Fullscreen color, spatial filter and two-image resolve operations.
     */
    COLOR_EFFECT,

    /**
     * @brief Combine the five prefiltered levels of the Unreal Bloom halo.
     */
    UNREAL_BLOOM_COMPOSITE,

    /**
     * @brief Composite two images through a crossfade, texture wipe or discrete geometry mask.
     */
    TRANSITION,

    /**
     * @brief Trilinear grading with a cached native 3D lookup.
     */
    LUT,

    /**
     * @brief Depth-of-field kernel consuming sampled scene depth.
     */
    BOKEH,

    /**
     * @brief Display the scene's normalized depth.
     */
    DEPTH_PREVIEW,

    /**
     * @brief Compare selected and unselected depth to prepare the outline.
     */
    OUTLINE_MASK,

    /**
     * @brief Filter and composite an outline or per-object Sobel contour.
     */
    OUTLINE,

    /**
     * @brief Detect luma and coverage discontinuities for SMAA.
     */
    SMAA_EDGES,

    /**
     * @brief Search edge runs and resolve four directional weights.
     */
    SMAA_WEIGHTS,

    /**
     * @brief Blend the original image with its dominant SMAA neighbor.
     */
    SMAA_BLEND,

    /**
     * @brief Cache the radii of rotated halftone marks in a packed atlas.
     */
    HALFTONE_ATLAS,

    /**
     * @brief Resolve the colored halftone plates over the original coverage.
     */
    HALFTONE_RESOLVE,

    /**
     * @brief Resolve nearest-neighbor low-resolution color with depth and normal edges.
     */
    RENDER_PIXELATED,

    /**
     * @brief Evaluate a geometry-guided ambient occlusion or reflection stage.
     */
    OCCLUSION,

    /**
     * @brief Encode an untextured view-space normal into the scene color.
     */
    NORMAL,

    /**
     * @brief Encode an object-space or tangent-space normal from a material map.
     */
    NORMAL_MAPPED,

    /**
     * @brief Colored point sprites without sampling material textures.
     */
    POINT,

    /**
     * @brief Point sprites with a color map, alpha map or both.
     */
    POINT_MAPPED,

    /**
     * @brief Premultiplied Gaussian splats expanded from camera-sorted ellipses.
     */
    GAUSSIAN,

    /**
     * @brief Full wide-line strip with dash, join, width and vertex tint options.
     */
    WIDE_LINE,

    /**
     * @brief Compact two-triangle wide line using only its endpoints.
     */
    WIDE_LINE_QUAD,

    /**
     * @brief Project reflected color from the capture rendered by the compositor.
     */
    PLANAR_MIRROR,

    /**
     * @brief Fade a planar reflection using the capture's reconstructed height.
     */
    DEPTH_MIRROR,

    /**
     * @brief Depth-only caster sampling independent base and green-channel alpha maps.
     */
    SHADOW_ALPHA_MAP,

    /**
     * @brief Camera-facing quad without sampled images.
     */
    SPRITE,

    /**
     * @brief Camera-facing quad sampling a base color and coverage texture.
     */
    SPRITE_MAPPED,

    /**
     * @brief Camera-facing quad with independently transformed green-channel alpha.
     */
    SPRITE_ALPHA,

    /**
     * @brief Grayscale or channel-packed camera depth without texture coverage.
     */
    MESH_DEPTH,

    /**
     * @brief Camera depth with cutout coverage from base and independent alpha images.
     */
    MESH_DEPTH_MAPPED,

    /**
     * @brief Masked or clipped shadow pixel shader for the displaced depth vertex.
     */
    SHADOW_DISPLACED,

    /**
     * @brief Unlit raster with independently mapped baked irradiance, occlusion and alpha.
     */
    BASIC_MAPS,

    /**
     * @brief View-space baked shading without a base-color image.
     */
    MATCAP,

    /**
     * @brief View-space baked shading modulated by a base-color image.
     */
    MATCAP_MAPPED,

    /**
     * @brief Banded direct light without a base-color image.
     */
    TOON,

    /**
     * @brief Banded direct light modulated by a base-color image.
     */
    TOON_MAPPED,

    /**
     * @brief Unlit material with a vertex-interpolated cube ray and optional baked maps.
     */
    BASIC_CUBE,

    /**
     * @brief Lambert or Phong surface using an explicit cube instead of scene irradiance.
     */
    LIT_CUBE,

    /**
     * @brief Explicit classic environment and a base-color texture.
     */
    LIT_CUBE_MAPPED,

    /**
     * @brief Estimate contact occlusion on the reduced opaque scene grid.
     */
    SCENE_AO_GATHER,

    /**
     * @brief Denoise opaque scene AO using depth and world-space normal guides.
     */
    SCENE_AO_FILTER,

    /**
     * @brief Bilaterally reconstruct AO and remove the blocked ambient contribution.
     */
    SCENE_AO_RESOLVE,

    /**
     * @brief Gather screen-space and world-space irradiance on the reduced opaque grid.
     */
    SCENE_GI_GATHER,

    /**
     * @brief Apply one axis of the diffuse bilateral filter.
     */
    SCENE_GI_FILTER,

    /**
     * @brief Combine compatible diffuse history and write new receiver guides.
     */
    SCENE_GI_HISTORY,

    /**
     * @brief Add reconstructed diffuse irradiance to the opaque color.
     */
    SCENE_GI_RESOLVE,

    /**
     * @brief Trace the opaque specular guide into beauty or a signed history atlas.
     */
    SCENE_SSR_TRACE,

    /**
     * @brief Reconstruct the signed atlas correction at full scene resolution.
     */
    SCENE_SSR_RESOLVE,

    /**
     * @brief Resolve a bottom-up four-sample raster on fixed-grid devices.
     */
    MIRRORED_RESOLVE,

    /**
     * @brief Transfer resolved color between native output formats without applying a curve.
     */
    OUTPUT_COPY,

    /**
     * @brief Instanced camera rays writing the first occupied depth.
     */
    VOLUME,

    /**
     * @brief Resolve a camera-adaptive grid over the completed scene color.
     */
    COORDINATE
};

/**
 * @brief Describe a pipeline without retaining material identities or mutable uniform values.
 */
struct PipelineKey {
    /**
     * @brief Shader pair, destination format and coverage sample count.
     */
    Program     program_{};
    DXGI_FORMAT format_{DXGI_FORMAT_R8G8B8A8_UNORM};
    UINT        samples_{1};

    /**
     * @brief Packed blend factors and equations. Dynamic constants stay outside the key.
     */
    std::uint32_t blend_{BlendKey(MaterialBlendMode::NONE)};

    /**
     * @brief Triangle culling, depth comparison and write policy.
     */
    MaterialSide  side_{MaterialSide::DOUBLE};
    DepthFunction compare_{DepthFunction::LESS_EQUAL};
    bool          depth_test_{};
    bool          depth_write_{};
    bool          color_write_{true};
    bool          mirrored_{};

    /**
     * @brief Select vertex deformation independently of the number of joints or weights.
     */
    bool deformed_{};

    /**
     * @brief Whether the lit pixel shader samples the current View's shadow atlas.
     */
    bool shadows_{};

    /**
     * @brief Select the optical fragment program only for actual transmission draws.
     */
    bool transmission_{};

    /**
     * @brief Enable the coating lobe when a nonzero clearcoat layer is present.
     */
    bool clearcoat_{};

    /**
     * @brief Use the shadow coverage shader for a transparent receiver.
     */
    bool shadow_receiver_{};

    /**
     * @brief Compile the shared fiber and thin-film variant only for active materials.
     */
    bool substrate_{};

    /**
     * @brief Native primitive class. Line lists and strips share the same PSO.
     */
    D3D12_PRIMITIVE_TOPOLOGY_TYPE topology_{D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE};

    /**
     * @brief Select smooth alpha and clipping, including native coverage on MSAA targets.
     */
    bool alpha_coverage_{};

    /**
     * @brief Compile mesh coverage with a source-position interpolant and stochastic discard.
     */
    bool alpha_hash_{};

    /**
     * @brief Fetch per-placement transforms, tint and pose offsets via native instance ID.
     */
    bool instanced_{};

    /**
     * @brief Scale the source RGB term in the fragment shader for mixed constant factors.
     */
    bool scale_blend_source_{};

    /**
     * @brief Use dynamic bias when supported or the integer units and float slope used by
     * the original D3D12 rasterizer description.
     */
    bool  dynamic_depth_bias_{};
    INT   depth_bias_{};
    float slope_depth_bias_{};

    /**
     * @brief Select the depth vertex variant that samples authored height.
     */
    bool displacement_{};

    /**
     * @brief Render to the opaque scene's color, world normal and ambient attachments.
     */
    bool ambient_guide_{};

    /**
     * @brief Store a linear diffuse response when the View gathers bounced light.
     */
    bool diffuse_guide_{};

    /**
     * @brief Store the base specular single-scattering response for scene reflections.
     */
    bool reflection_guide_{};

    /**
     * @brief Identify vertex-pulled point sprites using either raster topology.
     * @return True when the vertex stage reads an immutable point stream.
     */
    [[nodiscard]] bool IsPoint() const noexcept {
        return program_ == Program::POINT || program_ == Program::POINT_MAPPED;
    }

    /**
     * @brief Check whether this pipeline expands a wide line in its vertex stage.
     * @return True for either the full strip or the compact quad data layout.
     */
    [[nodiscard]] bool IsWideLine() const noexcept {
        return program_ == Program::WIDE_LINE || program_ == Program::WIDE_LINE_QUAD;
    }

    /**
     * @brief Identify a depth-only shadow caster variant.
     * @return True for opaque or alpha-masked shadow writers.
     */
    [[nodiscard]] bool IsShadow() const noexcept {
        return program_ == Program::SHADOW || program_ == Program::SHADOW_MASK ||
               program_ == Program::SHADOW_CLIP || program_ == Program::SHADOW_ALPHA_MAP ||
               program_ == Program::SHADOW_DISPLACED;
    }

    /**
     * @brief Identify the camera depth programs that preserve original clip Z/W.
     * @return True for grayscale and both packed depth shader bindings.
     */
    [[nodiscard]] bool IsDepthMaterial() const noexcept {
        return program_ == Program::MESH_DEPTH || program_ == Program::MESH_DEPTH_MAPPED;
    }

    /**
     * @brief Identify surface programs sharing the full forward bindings and height layout.
     * @return True for lit, Toon and Matcap surfaces.
     */
    [[nodiscard]] bool IsForwardMaterial() const noexcept {
        return program_ == Program::LIT || program_ == Program::LIT_MAPPED ||
               program_ == Program::TOON || program_ == Program::TOON_MAPPED ||
               program_ == Program::MATCAP || program_ == Program::MATCAP_MAPPED ||
               program_ == Program::LIT_CUBE || program_ == Program::LIT_CUBE_MAPPED;
    }

    /**
     * @brief Check whether this program uses depth and scene-specific raster state.
     * @return True for one of the forward mesh shader variants.
     */
    [[nodiscard]] bool IsMesh() const noexcept {
        return program_ == Program::MESH || program_ == Program::MAPPED || IsForwardMaterial() ||
               program_ == Program::NORMAL || program_ == Program::NORMAL_MAPPED ||
               program_ == Program::SKY || program_ == Program::GAUSSIAN ||
               program_ == Program::VOLUME || IsShadow() ||
               IsPoint() || IsWideLine() || program_ == Program::PLANAR_MIRROR ||
               program_ == Program::DEPTH_MIRROR || program_ == Program::SPRITE ||
               program_ == Program::SPRITE_MAPPED || program_ == Program::SPRITE_ALPHA ||
               program_ == Program::BASIC_MAPS || program_ == Program::BASIC_CUBE ||
               IsDepthMaterial();
    }

    /**
     * @brief Collapse states that give identical output for these shader variants.
     * @return Fixed-function state ready for lookup and native pipeline creation.
     */
    [[nodiscard]] PipelineKey Canonical() const noexcept {
        auto result = *this;

        /*
         * Native lines and points have no face to cull. Expanded point and line
         * strips also rasterize both sides regardless of mirroring.
         */
        if (result.topology_ != D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE || result.IsPoint() ||
            result.IsWideLine()) {
            result.side_ = MaterialSide::DOUBLE;
        }

        /*
         * The current unlit shaders consume no face semantic. Reversed triangles therefore
         * need only exchange their cull side, and a double-sided draw needs no winding key.
         */
        if (result.mirrored_ && result.side_ != MaterialSide::DOUBLE) {
            result.side_ =
                result.side_ == MaterialSide::FRONT ? MaterialSide::BACK : MaterialSide::FRONT;
        }
        result.mirrored_ = false;

        /*
         * Disabled depth or color stages cannot use their authored comparison or blend state.
         */
        if (!result.depth_test_) {
            result.compare_     = DepthFunction::ALWAYS;
            result.depth_write_ = false;
        }
        if (!result.color_write_) {
            result.blend_              = BlendKey(MaterialBlendMode::NONE);
            result.scale_blend_source_ = false;
        }
        return result;
    }

    /**
     * @brief Return a compact PSO identity independent of draw constants or geometry addresses.
     * @pre Canonical winding and disabled state have already been folded into observable state.
     */
    [[nodiscard]] PipelineId Id() const noexcept {
        static_assert(unsigned(Program::COORDINATE) < (1u << 7));
        static_assert(D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE < (1u << 2));
        /*
         * Render targets only use supported power-of-two sample counts. Store that exponent
         * in three bits so the complete resolved blend and raster state fit one word.
         * Canonicalization folds winding into the CullMode, freeing its bit for GI.
         * Native render targets use linear RGBA8, BGRA8, RGBA16F or UNKNOWN for depth-only PSOs.
         * These formats fit seven bits, leaving bit 13 for the specular guide.
         */
        static_assert(
            DXGI_FORMAT_R8G8B8A8_UNORM < 128 && DXGI_FORMAT_B8G8R8A8_UNORM < 128 &&
            DXGI_FORMAT_R16G16B16A16_FLOAT < 128);
        /*
         * Keep the low six program bits in place. Bit 25 is the remaining
         * free raster bit and distinguishes the new program from program zero.
         */
        const UINT64 program = (UINT64(program_) & 63u) | ((UINT64(program_) >> 6) << 25);
        const UINT64 raster =
            program | UINT64(format_) << 6 | UINT64(reflection_guide_) << 13 |
            UINT64(std::countr_zero(samples_)) << 14 | UINT64(side_) << 17 |
            UINT64(compare_) << 19 | UINT64(depth_test_) << 22 | UINT64(depth_write_) << 23 |
            UINT64(color_write_) << 24 | UINT64(diffuse_guide_) << 26 | UINT64(deformed_) << 27 |
            UINT64(shadows_) << 28 | UINT64(transmission_) << 29 | UINT64(clearcoat_) << 30 |
            UINT64(shadow_receiver_) << 31 | UINT64(substrate_) << 32 | UINT64(topology_) << 33 |
            UINT64(ambient_guide_) << 35 | UINT64(alpha_coverage_) << 36 |
            UINT64(alpha_hash_) << 37 | UINT64(instanced_) << 38 |
            UINT64(scale_blend_source_) << 39 | UINT64(blend_) << 40 |
            UINT64(dynamic_depth_bias_) << 62 | UINT64(displacement_) << 63;
        const UINT64 bias = UINT64(static_cast<std::uint32_t>(depth_bias_)) |
                            UINT64(std::bit_cast<std::uint32_t>(slope_depth_bias_)) << 32;
        return {raster, bias};
    }
};

}  // namespace XOS::Nerion::Detail::D3D
#endif
