/**
 * @file scene-ao.cc
 * @brief Gather, filter and remove the blocked ambient light from the opaque raster.
 */

#include "encoder.h"
#include "image-input.h"

#include <cstring>
#include <glm/gtc/matrix_inverse.hpp>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Reconstruct and subtract the occluded ambient energy using native fullscreen draws.
 * @param pass Scene AO controls and visible bounds.
 * @param lighting View projection and camera type for world-space reconstruction.
 * @param target Scene color in COMMON state with readable depth.
 * @param guides Shader-readable scene normal and ambient response.
 */
void Encoder::ResolveAmbientOcclusion(
    const DrawPass&      pass,
    const SceneLighting& lighting,
    Target&              target,
    const ScreenTargets& guides) {
    const auto&     screen = *pass.screen_lighting_;
    const auto&     ao     = *screen.occlusion_;
    const int       stride = ao.downsample_;
    const PixelSize size{
        (target.size_.width_ + stride - 1) / stride, (target.size_.height_ + stride - 1) / stride};
    constexpr std::array kFilterFormats{
        DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R16G16B16A16_FLOAT};
    auto& targets = PrepareScreenTargets(screen_scratch_, size, kFilterFormats);
    auto& gather  = *targets[0];
    auto& filter  = *targets[1];

    /*
     * Zero-to-one depth uses the same world projection as the opaque pass.
     * The projection scale converts the AO radius to screen pixels.
     */
    const auto&  projection = lighting.world_to_clip_;
    const Matrix inverse    = glm::inverse(projection);
    const float  pixelScale =
        0.5f * float(pass.clip_.height_) *
        glm::length(glm::vec3{projection[0][1], projection[1][1], projection[2][1]});
    const std::array rows{
        glm::vec4{screen.near_plane_,screen.far_plane_,ao.radius_,           ao.bias_            },
        glm::vec4{
                  ao.strength_,
                  ao.horizon_visibility_ ? -pixelScale : pixelScale,
                  float(stride),
                  lighting.eye_direction_.w},
        glm::vec4{
                  float(target.size_.width_),
                  float(target.size_.height_),
                  float(size.width_),
                  float(size.height_)      }
    };
    const auto controls = slot_->Upload(
        device_, sizeof(inverse) + sizeof(rows), D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
    std::memcpy(controls.data_, &inverse, sizeof(inverse));
    std::memcpy(controls.data_ + sizeof(inverse), rows.data(), sizeof(rows));
    auto* const list = slot_->list_.Get();
    list->SetGraphicsRootConstantBufferView(4, controls.Address());

    /*
     * The calling screen-lighting pass keeps the depth and guide images
     * readable through both the reduced filter and full-resolution resolve.
     */
    constexpr auto   kShaderRead = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    const ImageInput depth{target.depth_.Get(), kShaderRead, DXGI_FORMAT_R32_FLOAT};
    const ImageInput surface{guides[0]->color_.Get(), kShaderRead};
    const ImageInput ambient{guides[1]->color_.Get(), kShaderRead};
    const PixelRect  reduced{0, 0, size.width_, size.height_};
    const PixelRect  full{0, 0, target.size_.width_, target.size_.height_};
    const std::array gatherInputs{ambient, depth, surface, ambient};
    const std::array filterInputs{ImageInput{gather.color_.Get()}, depth, surface};
    const std::array resolveInputs{ImageInput{filter.color_.Get()}, depth, surface, ambient};
    DrawFullscreen(gather, reduced, reduced, Program::SCENE_AO_GATHER, 0, {}, gatherInputs);
    DrawFullscreen(filter, reduced, reduced, Program::SCENE_AO_FILTER, 0, {}, filterInputs);
    DrawFullscreen(target, full, pass.clip_, Program::SCENE_AO_RESOLVE, 0, {}, resolveInputs);
}

}  // namespace XOS::Nerion::Detail::D3D
