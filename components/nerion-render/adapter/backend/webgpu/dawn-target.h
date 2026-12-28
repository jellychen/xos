/**
 * @file dawn-target.h
 * @brief Manage an offscreen native WebGPU framebuffer and its reusable bindings.
 */

#ifndef NXR_NERION_RENDER_ADAPTER_BACKEND_WEBGPU_DAWN_TARGET_H
#define NXR_NERION_RENDER_ADAPTER_BACKEND_WEBGPU_DAWN_TARGET_H

#include "dawn-device.h"
#include "forward-pass.h"
#include "../../shadow-plan.h"
#include "../../../core/image.h"

#include <glm/vec4.hpp>
#include <array>
#include <map>
#include <tuple>

namespace XOS::Nerion::Detail {

/**
 * @brief Cache an immutable image and its sampling state until the last draw retires.
 */
struct DawnImage final {
    /**
     * @brief Native allocation, sampled view and filter settings.
     */
    wgpu::Texture     texture_;
    wgpu::TextureView view_;
    wgpu::Sampler     sampler_;

    /**
     * @brief Last frame that referenced the image.
     */
    std::uint64_t epoch_{};
};

/**
 * @brief Record a WebGPU pass on the owning renderer thread.
 */
class DawnTarget final {
public:

    /**
     * @brief Compile the forward shader and upload the fixed light tables.
     * @param source WebGPU raster source owned by the renderer.
     * @param samples Fixed coverage sample count, either one or four.
     * @throws std::invalid_argument For an unsupported sample count.
     * @throws std::runtime_error For device or pipeline failure.
     */
    explicit DawnTarget(std::string_view source, unsigned samples);

    /**
     * @brief Begin a frame with no pending mesh ranges.
     */
    void Begin();

    /**
     * @brief Register a texture by its pinned C++ owner identity.
     * @param id Stable owner address or zero for white.
     * @param data Borrowed tightly packed RGBA data.
     * @param size Positive texture extent.
     * @param format Linear, sRGB or binary16 RGBA format index.
     * @param flags Packed wrapping and minification and magnification filters.
     * @throws std::length_error On oversized images.
     */
    void Bind(std::uintptr_t id, const void* data, PixelSize size, unsigned format, unsigned flags);

    /**
     * @brief Append a draw with a reusable material group.
     * @param first Starting vertex.
     * @param count Triangle vertex count.
     * @param ids Albedo, emission, normal and parameter image identities.
     * @param mode Cached camera blend state.
     * @throws std::out_of_range If a required resource was not registered.
     */
    void Draw(
        unsigned                      first,
        unsigned                      count,
        std::array<std::uintptr_t, 4> ids,
        ForwardPass                   mode = ForwardPass::BLEND);

    /**
     * @brief Record a caster with a retained pair of alpha mask textures.
     * @param first First vertex of the shared triangle stream.
     * @param count Vertex count in the caster range.
     * @param command Encoded face, winding and optional mask record.
     * @param tile Inset viewport within the depth atlas.
     * @param ids Base and independent coverage image identities.
     * @throws std::runtime_error When a sampled image cannot be bound.
     */
    void Cast(
        unsigned                      first,
        unsigned                      count,
        unsigned                      command,
        PixelRect                     tile,
        std::array<std::uintptr_t, 2> ids);

    /**
     * @brief Submit the recorded scene without reading it back.
     * @param size Requested output resolution.
     * @param uniform Camera and light rows.
     * @param vertices Seven interleaved vectors per vertex.
     * @param angular Per-material response rows.
     * @param clear Encoded background color.
     * @param environment Environment image key.
     * @param sky Background image key.
     * @param plan Light-space projection data or null for an unshadowed view.
     * @param redraw Record depth even when culling removes all casters.
     * @throws std::length_error When frame resources exceed hardware limits.
     * @throws std::runtime_error On invalid device bindings.
     */
    void Submit(
        PixelSize                  size,
        std::span<const glm::vec4> uniform,
        std::span<const glm::vec4> vertices,
        std::span<const glm::vec4> angular,
        glm::vec4                  clear,
        std::uintptr_t             environment,
        std::uintptr_t             sky,
        const ShadowPlan*          plan,
        bool                       redraw);

    /**
     * @brief Wait for the latest submission and strip WebGPU row padding.
     * @return Top-down RGBA8 image with sRGB color channels.
     * @throws std::runtime_error If the staging buffer cannot be mapped.
     */
    [[nodiscard]] Image Read();

    /**
     * @brief Retrieve the number of actual forward pipeline creations.
     * @return Cumulative creation count for this renderer.
     */
    [[nodiscard]] std::uint64_t BuildCount() const noexcept {
        return builds_;
    }

private:

    /**
     * @brief Resize attachments on demand without invalidating the pipeline.
     * @param size New positive framebuffer dimensions.
     * @throws std::length_error For unsupported dimensions.
     */
    void Resize(PixelSize size);

    /**
     * @brief Allocate the sampled depth atlas and refresh light uniforms.
     * @param plan Active light projections or null for the one-texel fallback.
     * @param redraw True when this submission writes a new atlas.
     * @throws std::length_error For an extent beyond the physical texture limit.
     * @throws std::runtime_error For invalid resource bindings.
     */
    void PrepareShadows(const ShadowPlan* plan, bool redraw);

    /**
     * @brief Record depth before the camera samples it on the same queue.
     * @param encoder Command encoder retained through both render passes.
     */
    void DrawShadows(const wgpu::CommandEncoder& encoder);

    /**
     * @brief Fixed render states shared by every shader graph.
     */
    enum class Pass {
        /**
         * @brief Composite premultiplied radiance over the camera backdrop.
         */
        BLEND,
        /**
         * @brief Replace both color and alpha at opaque holdout depths.
         */
        MATTE,
        /**
         * @brief Attenuate the destination while preserving alpha.
         */
        ABSORPTION,
        /**
         * @brief Composite transparent surfaces while retaining the nearest opaque depth.
         */
        READ_ONLY,
        /**
         * @brief Record a single-sample depth atlas.
         */
        SHADOW
    };

    /**
     * @brief Build a fixed layout from the shared shader module.
     * @param pass Color blending or shadow depth operation.
     * @return Pipeline validated on the selected device.
     * @throws std::runtime_error On WebGPU validation failure.
     */
    [[nodiscard]] wgpu::RenderPipeline CreatePipeline(Pass pass) const;

    /**
     * @brief Each automatic layout requires its own bind groups.
     */
    struct Forward {
        /**
         * @brief Fixed pipeline, frame resources and per-image bindings with their last-use epoch.
         */
        wgpu::RenderPipeline pipeline_;
        wgpu::BindGroup      frame_;
        std::map<std::array<std::uintptr_t, 4>, std::pair<wgpu::BindGroup, std::uint64_t>> groups_;
    };

    /**
     * @brief Device, fixed sample count and shader shared by all render states.
     * @details Cache one layout per camera blend mode. Shadow depth has its own pipeline.
     */
    const DawnContext&     gpu_;
    const unsigned         samples_;
    wgpu::ShaderModule     shader_;
    std::array<Forward, 4> forward_;
    std::uint64_t          builds_{};

    /**
     * @brief Fixed depth pipeline, shared uniform rows and per-atlas view.
     */
    wgpu::RenderPipeline shadow_pipeline_;
    wgpu::Buffer         shadow_uniform_;
    wgpu::Texture        shadow_atlas_;
    wgpu::TextureView    shadow_view_;
    wgpu::BindGroup      shadow_frame_;

    /**
     * @brief Shared mask groups and camera stream ranges sorted by caster.
     */
    std::map<std::array<std::uintptr_t, 2>, std::pair<wgpu::BindGroup, std::uint64_t>> masks_;
    std::vector<std::tuple<unsigned, unsigned, unsigned, PixelRect, wgpu::BindGroup>>  casters_;

    /**
     * @brief Current frame number and framebuffer extent.
     */
    std::uint64_t epoch_{};
    PixelSize     size_{};

    /**
     * @brief Multisample color, depth and single-sample resolved image.
     */
    wgpu::Texture     color_, depth_, output_;
    wgpu::TextureView color_view_, depth_view_, output_view_;

    /**
     * @brief Fixed shading resources and grow-only per-frame streams.
     */
    wgpu::TextureView closure_lookup_;
    wgpu::Sampler     linear_;
    wgpu::Buffer      uniform_, optical_, vertices_, angular_, staging_;

    /**
     * @brief Frame bindings and the sampled views that determine their lifetime.
     */
    wgpu::TextureView environment_, sky_;

    /**
     * @brief Active images and groups, keyed by pinned texture identities.
     */
    std::map<std::uintptr_t, DawnImage> images_;

    /**
     * @brief Frame ranges in submission order and padded host readback storage.
     */
    std::vector<std::tuple<unsigned, unsigned, unsigned, wgpu::BindGroup>> draws_;
    std::vector<std::byte>                                                 padded_;
};

}

#endif
