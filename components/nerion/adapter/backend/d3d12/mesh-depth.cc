/**
 * @file mesh-depth.cc
 * @brief Bind the depth material's texture coordinates, packed output and height parameters.
 */

#include "encoder.h"
#include "root-bindings.h"
#include "../../texture-uv.h"
#include "../../../scene/ibl/specular-integration.h"

#include <array>
#include <cstring>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Reuse the existing native tables for a depth material's own texture sampling.
 * @param draw Source of base coverage and supported mesh UV channels.
 * @param surface Authored vertex displacement shared by camera and light-space depth.
 * @param alpha Optional separate coverage texture.
 * @param controls Packed output or shadow-mask mode, opacity, cutoff and whether maps are read.
 */
void Encoder::BindMeshDepth(
    const Draw&                           draw,
    const MeshLitParameters&              surface,
    const std::shared_ptr<const Texture>& alpha,
    glm::vec4                             controls) {
    auto*       list   = slot_->list_.Get();
    const auto& base   = draw.Material().map_;
    const auto& height = surface.displacement_map_;
    const bool  mapped = controls.w != 0;
    const bool  hasUv1 = !draw.geometry_->SecondaryUvs().empty();
    controls.w         = mapped ? float(unsigned(bool(base)) | (unsigned(bool(alpha)) << 3)) : 0.0f;
    const auto       alphaUv  = PackTextureUv(mapped ? alpha : nullptr, hasUv1);
    const auto       heightUv = PackTextureUv(height, hasUv1);
    const std::array parameters{
        controls,
        glm::vec4{surface.displacement_scale_, surface.displacement_bias_, 0, 0},
        alphaUv[0],
        alphaUv[1],
        heightUv[0],
        heightUv[1]
    };
    const auto upload =
        slot_->Upload(device_, sizeof(parameters), D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
    std::memcpy(upload.data_, parameters.data(), sizeof(parameters));
    list->SetGraphicsRootConstantBufferView(4, upload.Address());
    if (mapped) {
        /*
         * Both tables required by the shader must be valid on binding-tier-1 devices.
         * Missing inputs point to a resident image and are skipped by the coverage flags.
         */
        const auto& baseImage  = base ? base : alpha ? alpha : SpecularIntegration();
        const auto& alphaImage = alpha ? alpha : baseImage;
        BindImage(textures_.Get(baseImage, *slot_));
        BindImage(textures_.Get(alphaImage, *slot_), kClearcoatImageRoot);
        BindDescriptorTable(2, textures_.Sampler(baseImage->Sampling()));
        BindDescriptorTable(
            kClearcoatSamplerRoot, textures_.Sampler(alphaImage->Sampling()));
    }
    if (height) {
        BindHeightMap(height);
    }
}

/**
 * @brief Borrow the unused substrate binding for depth or normal vertex displacement.
 * @param height Authored image whose upload remains readable in the vertex stage.
 */
void Encoder::BindHeightMap(const std::shared_ptr<const Texture>& height) {
    BindImage(textures_.Get(height, *slot_), kSubstrateImageRoot);
    BindDescriptorTable(
        kSubstrateSamplerRoot, textures_.Sampler(height->Sampling()));
}

}  // namespace XOS::Nerion::Detail::D3D
