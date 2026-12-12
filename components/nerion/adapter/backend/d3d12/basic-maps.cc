/**
 * @file basic-maps.cc
 * @brief Bind independently authored auxiliary maps without using the forward light block.
 */

#include "encoder.h"
#include "root-bindings.h"
#include "../../material-cube-uniforms.h"
#include "../../raster-instance.h"
#include "../../texture-uv.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <numbers>

namespace XOS::Nerion::Detail::D3D {
namespace {

/**
 * @brief Append vertex matrices, camera ray and strength UV to a Basic cube draw.
 */
struct BasicCubeUniforms {
    /**
     * @brief Rotation and blend policy shared with lit material cubes.
     */
    MaterialCubeUniforms cube_;

    /**
     * @brief Local-to-world position and inverse-transpose normal transforms.
     */
    Matrix model_;
    Matrix normal_;

    /**
     * @brief Perspective camera origin or orthographic incident direction.
     */
    glm::vec4 eye_;

    /**
     * @brief UV transform of the red-channel blend strength.
     */
    TextureUv strength_;
};

static_assert(sizeof(BasicCubeUniforms) == 15 * sizeof(glm::vec4));

}  // namespace

/**
 * @brief Upload Basic controls and reuse the three native coating bindings for its auxiliary maps.
 * @param draw Packet providing the frozen material and the geometry's available UV channels.
 * @param cubeView Camera used for vertex rays, or null for ordinary mapped Basic.
 * @param bindTables Whether these map descriptors need to be rebound for this draw.
 */
void Encoder::BindBasicMaps(const Draw& draw, const SceneLighting* cubeView, bool bindTables) {
    const auto& material  = draw.Material();
    const auto& basic     = material.unlit_;
    const auto& base      = material.map_;
    const auto& alpha     = material.AlphaMap();
    const auto& light     = basic.light_map_;
    const auto& ao        = basic.ao_map_;
    const auto& strength  = basic.specular_map_;
    const bool  usesAo    = ao && basic.ao_map_intensity_ != 0;
    const bool  secondary = !draw.geometry_->SecondaryUvs().empty();

    /*
     * The mask cutoff uses straight texture and tint alpha. Keep draw opacity separate
     * so an inherited fade changes blending without shrinking a MASK silhouette.
     */
    const float cutoff = basic.alpha_mode_ == MeshBasicOptions::AlphaMode::MASK
                             ? (std::max)(0.0f, basic.alpha_cutoff_)
                             : 0.0f;
    const auto  flags  = unsigned(bool(base)) | unsigned(bool(alpha)) << 1 |
                       unsigned(bool(light)) << 2 | unsigned(usesAo) << 3 |
                       unsigned(basic.alpha_mode_ != MeshBasicOptions::AlphaMode::OPAQUE_ALPHA)
                           << 4 |
                       unsigned(cubeView && strength) << 5;
    const std::array<const std::shared_ptr<const Texture>*, 3> maps{
        alpha ? &alpha : nullptr, light ? &light : nullptr, usesAo ? &ao : nullptr};
    const auto&              fallback = base     ? base
                                        : alpha  ? alpha
                                        : light  ? light
                                        : usesAo ? ao
                                                 : material.EnvironmentAtlas();
    std::array<glm::vec4, 8> parameters{
        glm::vec4{
                  basic.light_map_intensity_ * std::numbers::inv_pi_v<float>,
                  basic.ao_map_intensity_,
                  cutoff, material.Opacity()                                                                       },
        glm::vec4{
                  float(flags), float(material.RasterBlendMode() != MaterialBlendMode::NONE), 0,                  0}
    };
    auto* list = slot_->list_.Get();

    /*
     * Initialize every tier-1 table. A live GPU cube can be the only image on
     * the material, so unused 2D bindings can use a typed null descriptor.
     */
    const auto bind = [&](const std::shared_ptr<const Texture>& map, UINT imageRoot, UINT sampler) {
        BindImage(
            map ? textures_.Get(map, *slot_) : nullptr,
            imageRoot,
            map ? DXGI_FORMAT_UNKNOWN : DXGI_FORMAT_R8G8B8A8_UNORM);
        BindDescriptorTable(
            sampler, textures_.Sampler(map ? map->Sampling() : TextureSampling{}));
    };
    if (bindTables) {
        bind(fallback, 1, 2);
    }
    for (unsigned slot = 0; slot < maps.size(); ++slot) {
        const auto& map          = maps[slot] ? *maps[slot] : fallback;
        const auto  uv           = PackTextureUv(map, secondary);
        parameters[2 + 2 * slot] = uv[0];
        parameters[3 + 2 * slot] = uv[1];
        if (bindTables) {
            bind(map, kClearcoatImageRoot + slot, kClearcoatSamplerRoot + slot);
        }
    }
    const auto bytes = sizeof(parameters) + (cubeView ? sizeof(BasicCubeUniforms) : 0);
    const auto block =
        slot_->Upload(device_, bytes, D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
    std::memcpy(block.data_, parameters.data(), sizeof(parameters));
    if (cubeView) {
        /*
         * Several meshes can share descriptors but still need separate vertex
         * transforms. Compact instances override the model basis in the shader.
         */
        const auto              eye = cubeView->eye_direction_.w > 0
                                          ? glm::vec4{-glm::vec3(cubeView->eye_direction_), 0}
                                          : glm::vec4{glm::vec3(cubeView->camera_), 1};
        BasicCubeUniforms cube{
            .cube_     = MaterialCubeUniforms::Pack(draw, basic.environment_, true),
            .model_    = draw.model_,
            .normal_   = RasterNormalMatrix(draw.model_),
            .eye_      = eye,
            .strength_ = PackTextureUv(strength, secondary)};
        /*
         * Only the upper 3x3 transforms a normal. Reserve zero in the winding
         * slot for lines, whose reflection ray is always the front ray.
         */
        if (draw.Wireframe()) {
            cube.normal_[3][3] = 0.0f;
        }
        std::memcpy(block.data_ + sizeof(parameters), &cube, sizeof(cube));
        if (bindTables) {
            bind(strength ? strength : fallback, kSubstrateImageRoot, kSubstrateSamplerRoot);
        }
    }
    list->SetGraphicsRootConstantBufferView(4, block.Address());
}

}  // namespace XOS::Nerion::Detail::D3D
