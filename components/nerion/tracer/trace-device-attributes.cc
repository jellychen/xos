/**
 * @file trace-device-attributes.cc
 * @brief Assemble optional shading records in one immutable attribute buffer.
 */

#include "trace-device-attributes.h"
#include "trace-emitters.h"

#include <glm/gtc/matrix_inverse.hpp>

#include <bit>
#include <cstring>
#include <unordered_map>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Keep vector indices exact when passed through floating point material fields.
 */
constexpr std::size_t kRecordLimit = 1u << 24;

/**
 * @brief Compute the constant component of mesh radiance in linear space.
 * @param draw Captured surface and material flags.
 * @return Emission before optional texture modulation.
 */
glm::vec3 Emission(const Draw& draw) noexcept {
    const auto* surface = draw.Material().Surface();
    if (!surface || !draw.Material().Lit() || !(surface->emissive_intensity_ > 0)) {
        return {};
    }
    const auto e = surface->emissive_;
    return glm::max(glm::vec3{e.r_, e.g_, e.b_}, 0.0f) * surface->emissive_intensity_;
}

/**
 * @brief Resolve the Phong specular intensity map without retaining additional owners.
 * @param draw Captured draw.
 * @return Optional texture borrowed from this draw.
 */
const Texture* SpecularMap(const Draw& draw) noexcept {
    const auto* phong = draw.Material().Phong();
    return phong ? phong->specular_map_.get() : nullptr;
}

/**
 * @brief Choose the normal source in the same order as CPU surface evaluation.
 * @param surface Captured lighting parameters, or null for an unlit draw.
 * @return Borrowed normal map, fallback height map or null when both are absent.
 */
const Texture* NormalSource(const MeshLitParameters* surface) noexcept {
    if (!surface) {
        return nullptr;
    }
    return surface->normal_map_ ? surface->normal_map_.get() : surface->bump_map_.get();
}

/**
 * @brief Gather the two groups of surface mask bindings in shader order.
 * @param draw Captured material and immutable map references.
 * @return Borrowed per-lobe images. A null slot retains its scalar control.
 */
std::array<const Texture*, 8> StandardMaps(const Draw& draw) noexcept {
    const auto* standard = draw.Material().Standard();
    if (!standard) {
        return {};
    }
    return {
        standard->metallic_roughness_map_.get(),
        standard->ao_map_.get(),
        standard->anisotropy_ > 0 ? standard->anisotropy_map_.get() : nullptr,
        standard->diffuse_roughness_ > 0 ? standard->diffuse_roughness_map_.get() : nullptr,
        standard->clearcoat_ > 0 ? standard->clearcoat_map_.get() : nullptr,
        standard->clearcoat_ > 0 ? standard->clearcoat_roughness_map_.get() : nullptr,
        standard->transmission_ > 0 ? standard->transmission_map_.get() : nullptr,
        standard->transmission_ > 0 ? standard->thickness_map_.get() : nullptr};
}

/**
 * @brief Collect shared textures and reserve one tightly packed block for each image.
 * @param map Optional image with immutable sampling settings.
 * @param offsets Address of the first descriptor vector, keyed by sampler identity.
 * @param count Running address of the next free vector.
 * @param channels UV channels referenced by this scene.
 * @param texels Size in vectors of the separate texel plane.
 * @return False when the texture cannot be addressed safely.
 */
bool RegisterMap(
    const Texture*                                   map,
    std::unordered_map<const Texture*, std::size_t>& offsets,
    std::size_t&                                     count,
    std::array<std::size_t, 4>&                      channels,
    std::size_t&                                     texels) {
    if (!map || !offsets.try_emplace(map, count).second) {
        return true;
    }
    const auto size    = map->GetImage().size_;
    const auto channel = map->Coordinates().channel_;
    if (map->IsRgba16f() || size.width_ <= 0 || size.height_ <= 0 || channel >= channels.size() ||
        count > kRecordLimit - 3) {
        return false;
    }
    const auto pixels = std::uint64_t(size.width_) * size.height_;
    if (pixels > UINT32_MAX || map->PixelBytes().size() != pixels * 4) {
        return false;
    }
    channels[channel] = 1;
    count += 3;
    const auto vectors = (pixels + 3) / 4;
    if (vectors > UINT32_MAX - texels) {
        return false;
    }
    texels += vectors;
    return true;
}

}  // namespace

/**
 * @brief Check whether the draw needs texture or emitter records.
 * @param draw Captured surface with immutable texture bindings.
 * @return True when the shader needs the auxiliary attribute buffer.
 */
bool NeedsTraceAttributes(const Draw& draw) noexcept {
    return draw.Material().map_ || SpecularMap(draw) || NormalSource(draw.Material().Surface()) ||
           Emission(draw) != glm::vec3{};
}

/**
 * @brief Use the same active lobe selection for device compatibility and texture packing.
 * @param draw Captured material with optional image bindings.
 * @return True if at least one mask affects the selected material.
 */
bool HasTraceStandardMaps(const Draw& draw) noexcept {
    for (const auto* map : StandardMaps(draw)) {
        if (map) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Pack texture descriptors, vertex frames and mesh lights for device shading.
 * @param scene Captured geometry and material bindings.
 * @param packed Device scene with fixed material records already allocated.
 * @param first First available vector after the normal and color planes.
 * @param stop Cancellation token monitored during large copies.
 * @param tangentBase Offset of the shared tangent plane, or zero when no map needs it.
 * @return False on cancellation, unsupported texture formats or record overflow.
 */
bool PackTraceAttributes(
    const TraceScene& scene,
    TraceDeviceScene& packed,
    std::size_t       first,
    TraceStopToken    stop,
    std::size_t&      tangentBase) {
    std::size_t                                     count = first;
    std::unordered_map<const Texture*, std::size_t> offsets;
    std::array<std::size_t, 4>                      channels{};
    bool                                            normals{}, lights{};
    std::size_t                                     texels{};
    const bool                                      standardMaps =
        (packed.shader_features_ & TraceDeviceScene::standard_maps_feature_) != 0;
    const auto auxiliary   = standardMaps ? 8u : 6u;
    const auto registerMap = [&](const Texture* map) {
        return RegisterMap(map, offsets, count, channels, texels);
    };
    if (!first || first > kRecordLimit) {
        return false;
    }
    for (std::size_t i = 0; i < scene.draws_.size(); ++i) {
        if ((i & 1023u) == 0 && stop.stop_requested()) {
            return false;
        }
        const auto& draw     = scene.draws_[i];
        const auto* surface  = draw.Material().Surface();
        const auto* normal   = NormalSource(surface);
        const auto* specular = SpecularMap(draw);
        const bool  emissive = Emission(draw) != glm::vec3{};
        const auto* color    = draw.Material().map_.get();
        if (!registerMap(color) || !registerMap(normal) || !registerMap(specular) ||
            !registerMap(emissive ? surface->emissive_map_.get() : nullptr)) {
            return false;
        }
        bool hasMasks{};
        if (standardMaps) {
            for (const auto* map : StandardMaps(draw)) {
                if (!registerMap(map)) {
                    return false;
                }
                hasMasks |= map != nullptr;
            }
        }
        if (color) {
            packed.materials_[5 * i + 3].w = float(offsets.at(color));
        }
        if (normal || specular || emissive || hasMasks) {
            if (count > kRecordLimit - auxiliary) {
                return false;
            }
            packed.materials_[5 * i + 4].w = float(count);
            count += auxiliary;
            normals |= normal != nullptr;
            lights |= emissive;
        }
    }
    /**
     * Each active plane is indexed by the same vertex IDs as the geometry.
     * Reconstruct positions from the already deformed triangles, including skinning.
     */
    const auto vertices = scene.vertices_.size();
    for (auto& channel : channels) {
        if (channel) {
            channel = count;
            count += vertices;
        }
    }
    tangentBase = normals ? count : 0;
    count += normals ? vertices : 0;
    const auto positionBase = count;
    count += normals || lights ? vertices : 0;
    if (count > kRecordLimit) {
        return false;
    }
    const auto emitters = lights ? TraceEmitters{scene, stop} : TraceEmitters{};
    const auto entries  = emitters.Entries();
    if (entries.size() > kRecordLimit - count || stop.stop_requested()) {
        return false;
    }
    /*
     * Keep descriptor and emitter addresses exactly representable as floats. The first UV row
     * stores each payload address as integer bits in its W lane.
     */
    auto imageBase = count + entries.size();
    if (texels > UINT32_MAX - imageBase) {
        return false;
    }
    packed.vertices_.resize(imageBase + texels);
    for (std::size_t i = 0; i < vertices; ++i) {
        if ((i & 4095u) == 0 && stop.stop_requested()) {
            return false;
        }
        const auto& vertex = scene.vertices_[i];
        for (std::size_t channel = 0; channel < channels.size(); ++channel) {
            if (channels[channel]) {
                packed.vertices_[channels[channel] + i] = {vertex.uv_[channel], 0, 0};
            }
        }
        if (normals) {
            packed.vertices_[tangentBase + i] = {vertex.tangent_, vertex.tangent_sign_};
        }
    }
    if (normals || lights) {
        for (std::size_t i = 0; i < scene.faces_.size(); ++i) {
            if ((i & 4095u) == 0 && stop.stop_requested()) {
                return false;
            }
            for (unsigned j = 0; j < 3; ++j) {
                packed.vertices_[positionBase + scene.faces_[i].vertices_[j]] =
                    scene.primitives_[i].positions_[j];
            }
        }
    }
    for (const auto& [map, offset] : offsets) {
        if (stop.stop_requested()) {
            return false;
        }
        const auto  size     = map->GetImage().size_;
        const auto& sampling = map->Sampling();
        const auto& uv       = map->UvTransform();
        const auto  flags    = unsigned(sampling.wrap_u_) | (unsigned(sampling.wrap_v_) << 2) |
                           (sampling.magnification_ == TextureSampling::Filter::LINEAR ? 16u : 0u) |
                           (map->ColorSpace() == TextureColorSpace::SRGB ? 32u : 0u);
        auto* block = packed.vertices_.data() + offset;
        block[0]    = {
            float(size.width_),
            float(size.height_),
            float(channels[map->Coordinates().channel_]),
            float(flags)};
        block[1]         = {uv[0], uv[1], uv[2], 0};
        block[2]         = {uv[4], uv[5], uv[6], 0};
        const auto bytes = map->PixelBytes();
        block[1].w       = std::bit_cast<float>(static_cast<std::uint32_t>(imageBase));
        std::memcpy(packed.vertices_.data() + imageBase, bytes.data(), bytes.size());
        imageBase += (bytes.size() + 15) / 16;
    }
    /**
     * The auxiliary block stores material maps, frame offsets, radiance and an
     * optional inverse transpose for object-space normal maps.
     */
    const auto address = [&](const Texture* map) { return map ? float(offsets.at(map)) : 0.0f; };
    for (std::size_t i = 0; i < scene.draws_.size(); ++i) {
        if ((i & 1023u) == 0 && stop.stop_requested()) {
            return false;
        }
        const auto offset = std::size_t(packed.materials_[5 * i + 4].w);
        if (!offset) {
            continue;
        }
        const auto& draw    = scene.draws_[i];
        const auto& surface = *draw.Material().Surface();
        const auto* normal  = NormalSource(&surface);
        auto*       block   = packed.vertices_.data() + offset;
        block[0]            = {
            address(normal),
            address(SpecularMap(draw)),
            surface.normal_scale_.x_,
            surface.normal_scale_.y_};
        block[1] = {float(tangentBase), float(positionBase), 0, 0};
        if (standardMaps) {
            const auto maps = StandardMaps(draw);
            block[6] = {address(maps[0]), address(maps[1]), address(maps[2]), address(maps[3])};
            block[7] = {address(maps[4]), address(maps[5]), address(maps[6]), address(maps[7])};
        }

        /*
         * Frame Z selects tangent normals (0), object normals (1) or height differences
         * (-1). Height maps use the same UV and tangent planes as tangent normals.
         * A singular object transform leaves the inverse transpose zeroed.
         */
        if (surface.normal_map_ && surface.normal_map_space_ == NormalMapSpace::OBJECT) {
            const glm::mat3 model{draw.model_};
            block[1].z = 1;
            if (glm::determinant(model) != 0) {
                const auto matrix = glm::inverseTranspose(model);
                for (unsigned column = 0; column < 3; ++column) {
                    block[3 + column] = {matrix[column], 0};
                }
            }
        } else if (normal) {
            if (!surface.normal_map_) {
                block[0].z = surface.bump_scale_;
                block[1].z = -1;
            }
            if (normal->Coordinates().channel_ != 0) {
                block[1].x = 0;
            }
        }
        const auto emission = Emission(draw);
        if (emission != glm::vec3{}) {
            block[2]   = {emission, address(surface.emissive_map_.get())};
            block[1].w = entries.empty()
                             ? 0
                             : float(
                                   glm::dot(emission, glm::vec3{0.2126f, 0.7152f, 0.0722f}) /
                                   entries.back().cumulative_);
        }
    }
    /**
     * Gradient alpha is unused by diffuse lighting. Store the normalized emitter
     * CDF location there so kernels can sample one triangle without a new binding.
     */
    if (!entries.empty()) {
        packed.view_[8].w = float(count);
        packed.view_[9].w = float(entries.size());
        for (const auto& entry : entries) {
            if (entry.triangle_ >= kRecordLimit ||
                ((count & 4095u) == 0 && stop.stop_requested())) {
                return false;
            }
            packed.vertices_[count++] = {
                float(entry.cumulative_ / entries.back().cumulative_),
                float(entry.triangle_),
                float(positionBase),
                0};
        }
    }
    packed.shader_features_ |= TraceDeviceScene::color_map_feature_;
    return true;
}

}  // namespace XOS::Nerion::Detail
