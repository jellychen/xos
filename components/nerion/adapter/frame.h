/**
 * @file frame.h
 * @brief Backend-neutral frame in execution order. Reused by the compositor on subsequent frames.
 */

#ifndef NXR_ADAPTER_FRAME_H
#define NXR_ADAPTER_FRAME_H

#include "../core/mesh-instance-stats.h"
#include "../postprocess/pass/bokeh.h"
#include "../postprocess/pass/halftone-atlas.h"
#include "../postprocess/pass/halftone.h"
#include "../postprocess/pass/image-pass.h"
#include "../postprocess/pass/lut.h"
#include "../postprocess/pass/outline.h"
#include "../postprocess/pass/render-pixelated.h"
#include "../postprocess/pass/smaa-weights.h"
#include "../postprocess/pass/occlusion-pass.h"
#include "../postprocess/pass/shader-pass.h"
#include "../postprocess/pass/unreal-bloom-composite.h"
#include "canvas-instance.h"
#include "pass/canvas-pass.h"
#include "pass/clear-pass.h"
#include "pass/composite-pass.h"
#include "pass/copy-color.h"
#include "pass/coordinate-pass.h"
#include "pass/depth-preview-pass.h"
#include "pass/draw-pass.h"
#include "draw.h"
#include "pass/output-pass.h"
#include "raster-material.h"
#include "scene-lighting.h"
#include "pass/skia-pass.h"
#include "frame-target.h"
#include "planar-depth-uniforms.h"
#include "../postprocess/pass/transition.h"

#include <memory>
#include <optional>
#include <variant>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Backend-neutral frame in execution order. Reused by the compositor on subsequent frames.
 */
struct Frame {
    /**
     * @brief Physical attachments in planning order. Slot zero is reserved for composed output.
     */
    std::vector<FrameTarget> targets_;

    /**
     * @brief Index consumed by presentation or readback after all passes complete.
     * @details A full-size scene can supply the output from a retained or transient attachment.
     * Slot zero remains a placeholder when this index selects another attachment.
     */
    unsigned output_target_{};

    /**
     * @brief Read the physical extent that the host or readback operation will consume.
     */
    [[nodiscard]] PixelSize OutputSize() const noexcept {
        return targets_[output_target_].size_;
    }

    /**
     * @brief Select whether presentation or readback consumes the View's own backing image.
     * @return True when the backend must preserve ownership and sampling state after output.
     */
    [[nodiscard]] bool HasRetainedOutput() const noexcept {
        return output_target_ != 0 && static_cast<bool>(targets_[output_target_].image_);
    }

    /**
     * @brief Determine whether glass can filter the entire resolved opaque source in place.
     * @param pass Draw pass consuming the linear backdrop.
     * @return True when a separate mip-capable image already stores the exact view rectangle.
     */
    [[nodiscard]] bool SamplesResolvedTransmission(const DrawPass& pass) const noexcept {
        // A target still receiving draws cannot serve as their sampled color source.
        if (!pass.transmission_source_ || *pass.transmission_source_ == pass.target_ ||
            pass.screen_lighting_) {
            return false;
        }
        const auto& source = targets_[*pass.transmission_source_];
        return source.transmission_backdrop_ &&
               pass.clip_ == PixelRect{0, 0, source.size_.width_, source.size_.height_};
    }

    /**
     * @brief Transient color attachments shared by isolated groups, transitions and image effects.
     */
    std::vector<unsigned> post_process_scratch_;

    /**
     * @brief Reflected scene attachments reusable once an earlier View has drawn its mirrors.
     */
    std::vector<unsigned> planar_scratch_;

    /**
     * @brief Transient attachments reused by sequential captures of transmissive back faces.
     */
    std::vector<unsigned> transmission_scratch_;

    /**
     * @brief Depth reconstruction and blending data for captures that read shader-visible depth.
     */
    std::vector<PlanarDepthUniforms> planar_depth_;

    /**
     * @brief Intermediate parent attachments that nested View effects must keep alive.
     */
    std::vector<unsigned> occupied_scratch_;

    /**
     * @brief Lazily sampled film grain phase shared by every animated Film pass in a submission.
     */
    std::optional<float> film_phase_;

    /**
     * @brief Shared packet storage addressed by draw passes.
     */
    std::vector<Draw> draws_;

    /**
     * @brief Exact native command counts accumulated by scene encoders on the submission thread.
     */
    mutable MeshInstanceStats mesh_instance_stats_;

    /**
     * @brief Record the native color commands of an InstancedMesh placement or batch.
     * @param draw First placement represented by the submitted commands.
     * @param count Number of distinct placements submitted together.
     * @param commands Native draw count, including the optional separate back-face command.
     */
    void RecordMeshInstances(
        const Draw& draw, std::size_t count, unsigned commands = 1) const noexcept {
        if (draw.instance_group_) {
            mesh_instance_stats_.placements_ += count;
            mesh_instance_stats_.draw_calls_ += commands;
        }
    }

    /**
     * @brief World-space lighting for each scene draw pass.
     */
    std::vector<SceneLighting> lighting_;

    /**
     * @brief Projected material state for cameras and shadow faces, with zero reserved for
     * defaults.
     */
    std::vector<RasterMaterial> raster_materials_;

    /**
     * @brief Borrow the fragment state for a draw or shadow face.
     * @param index Frame-local block index, with zero selecting default state.
     */
    [[nodiscard]] const RasterMaterial& RasterState(unsigned index) const noexcept {
        static constexpr RasterMaterial kDefault{};
        return index ? raster_materials_[index] : kDefault;
    }

    /**
     * @brief Stable owner of light-space shadow plans shared by scene samples.
     */
    std::vector<std::unique_ptr<const ShadowPlan>> shadow_plans_;

    /**
     * @brief Packed rectangle instances addressed by canvas passes.
     */
    std::vector<CanvasInstance> canvas_;

    /**
     * @brief Independent Skia layers with targets kept live through their composite passes.
     */
    std::vector<SkiaPass> skia_;

    /**
     * @brief Format for newly prepared offscreen content, including update-only submissions.
     */
    bool hdr_{};

    /**
     * @brief Return whether intermediate color must preserve values above one.
     */
    [[nodiscard]] bool Hdr() const noexcept {
        return hdr_;
    }

    /**
     * @brief Ordered 3D, canvas, and composition passes.
     */
    std::vector<std::variant<
        ClearPass,
        DrawPass,
        CanvasPass,
        CoordinatePass,
        DepthPreviewPass,
        CompositePass,
        CopyColorPass,
        OutputPass,
        BokehPass,
        OcclusionPass,
        RenderPixelatedPass,
        OutlinePass,
        UnrealBloomCompositePass,
        SmaaWeightsPass,
        LutPass,
        HalftoneAtlasPass,
        HalftonePass,
        TransitionPass,
        ShaderPass,
        PostProcessPass>>
        passes_;

    /**
     * @brief Count consecutive layers that can share one render encoder.
     * @param first Index of a composite operation in the ordered pass list.
     * @return Length of the run, including the first layer.
     */
    [[nodiscard]] std::size_t CompositeCount(std::size_t first) const {
        const auto& layer = std::get<CompositePass>(passes_[first]);
        auto end = first + 1;
        while (end < passes_.size()) {
            /*
             * A new clear, different blend equation or destination must start
             * a fresh render pass. Never read the active color attachment.
             */
            const auto* next = std::get_if<CompositePass>(&passes_[end]);
            if (!next || next->clear_ || next->target_ != layer.target_ ||
                next->accumulate_ != layer.accumulate_ || next->source_ == layer.target_) {
                break;
            }
            ++end;
        }
        return end - first;
    }
};

}  // namespace XOS::Nerion::Detail
#endif
