/**
 * @file scene-gi.cc
 * @brief Record screen GI, world emitter integration and retained diffuse history.
 */

#include "encoder.h"
#include "image-input.h"
#include "root-bindings.h"
#include "../../indirect-history-uniforms.h"
#include "../../screen-diffuse-uniforms.h"

#include <cstring>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Gather, denoise and add opaque diffuse irradiance without changing coverage.
 * @param frame Owns previous history and the writable staging atlas.
 * @param pass Scene GI controls and output clip.
 * @param lighting Projection and eye used for reconstruction.
 * @param target Opaque beauty in COMMON state and shader-readable depth.
 * @param opaqueColor Original opaque beauty in COMMON state.
 * @param guides Shader-readable normal and diffuse response.
 */
void Encoder::ResolveIndirectLight(
    const Frame&         frame,
    const DrawPass&      pass,
    const SceneLighting& lighting,
    Target&              target,
    ID3D12Resource*      opaqueColor,
    const ScreenTargets& guides) {
    const auto&     screen = *pass.screen_lighting_;
    const int       stride = screen.indirect_->downsample_;
    const PixelSize size{
        (target.size_.width_ + stride - 1) / stride, (target.size_.height_ + stride - 1) / stride};
    constexpr std::array kFilterFormats{
        DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R16G16B16A16_FLOAT};
    auto& targets = PrepareScreenTargets(screen_scratch_, size, kFilterFormats);
    auto& gather  = *targets[0];
    auto& filter  = *targets[1];

    /*
     * Both filter directions share the projection. Pack their blocks into
     * one lease so gather and resolve can also use the first GPU address.
     */
    ScreenDiffuseUniforms uniforms{pass, lighting};
    const glm::vec4       extent{
        float(target.size_.width_),
        float(target.size_.height_),
        float(size.width_),
        float(size.height_)};
    constexpr auto kAlignment = D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT;
    static_assert(sizeof(uniforms) + sizeof(extent) <= kAlignment);
    const auto controls = slot_->Upload(device_, 2 * kAlignment, kAlignment);
    for (unsigned axis = 0; axis < 2; ++axis) {
        auto* const data = controls.data_ + axis * kAlignment;
        /*
         * The horizontal filter shares the gather constants. Only the vertical
         * filter uses a negative W, outside the gather's [0, 1) rotation range.
         */
        if (axis == 1) {
            uniforms.resolve_.w = -1.0f;
        }
        std::memcpy(data, &uniforms, sizeof(uniforms));
        std::memcpy(data + sizeof(uniforms), &extent, sizeof(extent));
    }

    constexpr auto   kShaderRead = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    const ImageInput depth{target.depth_.Get(), kShaderRead, DXGI_FORMAT_R32_FLOAT};
    const ImageInput normal{guides[0]->color_.Get(), kShaderRead};
    const ImageInput response{guides[2]->color_.Get(), kShaderRead};
    auto* const      emitters = world_light_uploads_.Stage(device_, *slot_, screen.emitters_);
    const PixelRect  reduced{0, 0, size.width_, size.height_};
    const std::array gatherInputs{ImageInput{opaqueColor}, depth, normal, response};
    const std::array horizontal{ImageInput{gather.color_.Get()}, depth, normal};
    const std::array vertical{ImageInput{filter.color_.Get()}, depth, normal};
    auto* const      list = slot_->list_.Get();
    list->SetGraphicsRootShaderResourceView(
        kWorldLightRecordsRoot, emitters->GetGPUVirtualAddress());
    list->SetGraphicsRootConstantBufferView(4, controls.Address());
    DrawFullscreen(gather, reduced, reduced, Program::SCENE_GI_GATHER, 0, {}, gatherInputs);
    DrawFullscreen(filter, reduced, reduced, Program::SCENE_GI_FILTER, 0, {}, horizontal);
    list->SetGraphicsRootConstantBufferView(4, controls.Address() + kAlignment);
    DrawFullscreen(gather, reduced, reduced, Program::SCENE_GI_FILTER, 0, {}, vertical);

    /*
     * The compositor owns history identity and invalidation. Record only
     * into the staging atlas while sampling the previous published target.
     */
    auto* resolved = &gather;
    if (const auto& history = screen.history_) {
        const auto get = [&](unsigned index) -> Target& {
            auto*& image = active_targets_[index];
            if (!image) {
                image = &ResolveTarget(frame.targets_[index], index);
            }
            return *image;
        };
        resolved       = &get(history->target_);
        auto& previous = history->previous_ ? get(*history->previous_) : gather;
        const IndirectHistoryUniforms reprojection{
            history->previous_projection_,
            uniforms.clip_to_world_,
            history->previous_eye_weight_,
            {glm::vec3{lighting.camera_}, float(stride)}
        };
        const auto data = slot_->Upload(device_, sizeof(reprojection), kAlignment);
        std::memcpy(data.data_, &reprojection, sizeof(reprojection));
        list->SetGraphicsRootConstantBufferView(4, data.Address());
        const PixelRect  atlas{0, 0, resolved->size_.width_, resolved->size_.height_};
        const std::array inputs{
            ImageInput{gather.color_.Get()}, depth, normal, ImageInput{previous.color_.Get()}};
        DrawFullscreen(*resolved, atlas, atlas, Program::SCENE_GI_HISTORY, 0, {}, inputs);
    }

    const PixelRect  full{0, 0, target.size_.width_, target.size_.height_};
    const std::array inputs{ImageInput{resolved->color_.Get()}, depth, normal, response};
    list->SetGraphicsRootConstantBufferView(4, controls.Address());
    DrawFullscreen(target, full, pass.clip_, Program::SCENE_GI_RESOLVE, 0, {}, inputs);
}

}  // namespace XOS::Nerion::Detail::D3D
