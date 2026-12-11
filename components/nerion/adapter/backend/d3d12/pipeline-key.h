/**
 * @file pipeline-key.h
 * @brief Encode only native fixed-function state and shader choices in a pipeline identity.
 */

#ifndef NXR_ADAPTER_D3D12_PIPELINE_KEY_H
#define NXR_ADAPTER_D3D12_PIPELINE_KEY_H

#include "graphics.h"
#include "../../../scene/material/side.h"
#include "../../../scene/material/depth-function.h"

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
    WIDE_LINE_QUAD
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
     * @brief Blend mode 0 replaces, 1 performs source-over and 2 adds premultiplied color.
     */
    unsigned blend_{};

    /**
     * @brief Triangle culling, depth comparison, writes and wireframe rasterization.
     */
    MaterialSide  side_{MaterialSide::DOUBLE};
    DepthFunction compare_{DepthFunction::LESS_EQUAL};
    bool          depth_test_{};
    bool          depth_write_{};
    bool          color_write_{true};
    bool          wireframe_{};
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
     * @brief Map pixel alpha to sample coverage on multisampled targets.
     */
    bool alpha_coverage_{};

    /**
     * @brief Compile mesh coverage with a source-position interpolant and stochastic discard.
     */
    bool alpha_hash_{};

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
               program_ == Program::SHADOW_CLIP;
    }

    /**
     * @brief Check whether this program uses depth and scene-specific raster state.
     * @return True for one of the forward mesh shader variants.
     */
    [[nodiscard]] bool IsMesh() const noexcept {
        return program_ == Program::MESH || program_ == Program::MAPPED ||
               program_ == Program::LIT || program_ == Program::LIT_MAPPED ||
               program_ == Program::NORMAL || program_ == Program::NORMAL_MAPPED ||
               program_ == Program::SKY || program_ == Program::GAUSSIAN || IsShadow() ||
               IsPoint() || IsWideLine();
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
            result.side_      = MaterialSide::DOUBLE;
            result.wireframe_ = false;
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
            result.blend_ = 0;
        }
        if (result.samples_ == 1) {
            result.alpha_coverage_ = false;
        }
        return result;
    }

    /**
     * @brief Return a compact PSO identity independent of draw constants or geometry addresses.
     */
    [[nodiscard]] UINT64 Id() const noexcept {
        static_assert(unsigned(Program::WIDE_LINE_QUAD) < (1u << 6));
        return UINT64(program_) | UINT64(format_) << 6 | UINT64(samples_) << 14 |
               UINT64(blend_) << 21 | UINT64(side_) << 23 | UINT64(compare_) << 25 |
               UINT64(depth_test_) << 28 | UINT64(depth_write_) << 29 | UINT64(color_write_) << 30 |
               UINT64(wireframe_) << 31 | UINT64(mirrored_) << 32 | UINT64(deformed_) << 33 |
               UINT64(shadows_) << 34 | UINT64(transmission_) << 35 | UINT64(clearcoat_) << 36 |
               UINT64(shadow_receiver_) << 37 | UINT64(substrate_) << 38 | UINT64(topology_) << 39 |
               UINT64(alpha_coverage_) << 42 | UINT64(alpha_hash_) << 43;
    }
};

}  // namespace XOS::Nerion::Detail::D3D
#endif
