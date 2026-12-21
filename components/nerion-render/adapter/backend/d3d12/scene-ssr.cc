/**
 * @file scene-ssr.cc
 * @brief Record D3D12 scene reflections and reconstruct their retained correction atlas.
 */

#include "encoder.h"
#include "root-bindings.h"
#include "../../screen-reflection-uniforms.h"

#include <cstring>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Trace visible and off-screen radiance against the same opaque scene.
 * @param frame Frame that retains current and previous correction atlases.
 * @param pass Scene bounds, environment and reflection quality controls.
 * @param lighting Projection and camera used when writing the guides.
 * @param target Opaque beauty destination and readable depth.
 * @param opaqueColor Stable opaque source with every mip in COMMON state.
 * @param guides Readable world normals and base specular response.
 * @param environment Readable environment atlas. Null binds the scene as an unused input.
 */
void Encoder::ResolveReflections(
    const Frame&         frame,
    const DrawPass&      pass,
    const SceneLighting& lighting,
    Target&              target,
    Target&              opaqueColor,
    const ScreenTargets& guides,
    ID3D12Resource*      environment) {
    const auto&                    screen  = *pass.screen_lighting_;
    const auto&                    history = screen.reflection_history_;
    auto* const                    list    = slot_->list_.Get();
    const ScreenReflectionUniforms uniforms{pass, lighting};
    const auto                     controls =
        slot_->Upload(device_, sizeof(uniforms), D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
    std::memcpy(controls.data_, &uniforms, sizeof(uniforms));
    list->SetGraphicsRootConstantBufferView(4, controls.Address());

    auto* const emitters = world_light_uploads_.Stage(device_, *slot_, screen.reflection_emitters_);
    list->SetGraphicsRootShaderResourceView(
        kWorldLightRecordsRoot, emitters->GetGPUVirtualAddress());

    constexpr auto   kShaderRead = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    const ImageInput opaque{opaqueColor.color_.Get()};
    std::array       inputs{
        opaque,
        ImageInput{target.depth_.Get(), kShaderRead, DXGI_FORMAT_R32_FLOAT},
        ImageInput{guides[0]->color_.Get(), kShaderRead},
        ImageInput{guides[3]->color_.Get(), kShaderRead},
        environment ? ImageInput{environment, kShaderRead}
        : opaque,
        opaque
    };
    const PixelRect full{0, 0, target.size_.width_, target.size_.height_};

    /*
     * A direct trace discards misses, leaving the existing IBL intact.
     * History records signed corrections in one half and receiver geometry in the other.
     */
    if (!history) {
        DrawFullscreen(target, full, pass.clip_, Program::SCENE_SSR_TRACE, 0, {}, inputs);
        return;
    }

    /*
     * Reuse the frame's target registry so per-View history stays alive through submission.
     * The compositor promotes the staging atlas only after a successful frame.
     */
    const auto get = [&](unsigned index) -> Target& {
        auto*& image = active_targets_[index];
        if (!image) {
            image = &ResolveTarget(frame.targets_[index], index);
        }
        return *image;
    };
    auto& atlas = get(history->target_);
    if (history->previous_) {
        inputs[5] = ImageInput{get(*history->previous_).color_.Get()};
    }
    const PixelRect historyRect{0, 0, atlas.size_.width_, atlas.size_.height_};
    DrawFullscreen(atlas, historyRect, historyRect, Program::SCENE_SSR_TRACE, 0, {}, inputs);
    inputs[5] = ImageInput{atlas.color_.Get()};
    DrawFullscreen(target, full, pass.clip_, Program::SCENE_SSR_RESOLVE, 0, {}, inputs);
}

}  // namespace XOS::Nerion::Detail::D3D
