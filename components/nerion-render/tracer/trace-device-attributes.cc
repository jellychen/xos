/**
 * @file trace-device-attributes.cc
 * @brief Assemble optional shading records in one immutable attribute buffer.
 */

#include "trace-device-attributes.h"
#include "trace-anisotropy.h"
#include "trace-emitters.h"
#include "../svm/closure-set.h"
#include "../svm/opcode.h"
#include "../svm/geometry-fields.h"

#include <glm/gtc/matrix_inverse.hpp>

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
 * @brief Resolve the shared Phong specular or standard metallic-roughness binding.
 * @param draw Captured draw.
 * @return Optional texture borrowed from this draw.
 */
const Texture* ParametersMap(const Draw& draw) noexcept {
    if (const auto* standard = draw.Material().Standard()) {
        return standard->metallic_roughness_map_.get();
    }
    const auto* phong = draw.Material().Phong();
    return phong ? phong->specular_map_.get() : nullptr;
}

/**
 * @brief Collect shared textures and reserve one tightly packed block for each image.
 * @param map Optional image with immutable sampling settings.
 * @param offsets Address of the first descriptor vector, keyed by sampler identity.
 * @param count Running address of the next free vector.
 * @param channels UV channels referenced by this scene.
 * @param indexed Store an image table slot in place of inline texture bytes.
 * @return False when the texture cannot be addressed safely.
 */
bool RegisterMap(
    const Texture*                                   map,
    std::unordered_map<const Texture*, std::size_t>& offsets,
    std::size_t&                                     count,
    std::array<std::size_t, 4>&                      channels,
    bool                                             indexed) {
    if (!map || !offsets.try_emplace(map, count).second) {
        return true;
    }
    const auto size    = map->GetImage().size_;
    const auto channel = map->Coordinates().channel_;
    if (size.width_ <= 0 || size.height_ <= 0 || channel >= channels.size() ||
        count > kRecordLimit - 3) {
        return false;
    }
    const auto pixels = std::uint64_t(size.width_) * size.height_;
    const auto bytes  = pixels * (map->IsRgba16f() ? 8u : 4u);
    if ((!indexed && bytes > (kRecordLimit - count - 3) * 16) ||
        map->PixelBytes().size() != bytes) {
        return false;
    }
    channels[channel] = 1;
    count += 3 + (indexed ? 0 : (bytes + 15) / 16);
    return true;
}

}  // namespace

bool NeedsTraceAttributes(const Draw& draw) noexcept {
    const auto* surface  = draw.Material().Surface();
    const auto* standard = draw.Material().Standard();
    return (standard && (standard->view_response_ || standard->closures_ ||
                         TraceAnisotropy(*standard) != 0.f)) ||
           draw.Material().map_ || ParametersMap(draw) ||
           (surface && (surface->normal_map_ || Emission(draw) != glm::vec3{}));
}

/**
 * @brief Assign a single device slot per immutable image, independent of UV views.
 * @param scene Captured draws pinning the source textures.
 * @param draws Root draws followed by the independent lobes of layered surfaces.
 * @param packed Receives owners only if all textures fit the device table.
 * @param first First free attribute row.
 * @param stop Cancellation between draws.
 * @param textureLimit Hardware image count available for the path material table.
 * @return False when device addressing or cancellation prevents scene submission.
 */
bool PackTraceAttributes(
    const TraceScene&     scene,
    std::span<const Draw> draws,
    TraceDeviceScene&     packed,
    std::size_t           first,
    TraceStopToken        stop,
    unsigned              textureLimit) {
    std::unordered_map<const void*, unsigned> slots;
    bool                                      oversized{};
    if (textureLimit) {
        /*
         * Keep sampler state on each view while uploading its image only once.
         * Exceeding the negotiated limit reverts the entire job to packed texels.
         */
        const auto collect = [&](const std::shared_ptr<const Texture>& view) {
            if (view) {
                const auto& owner = Texture::ImageSource(view);
                const auto  size  = owner->GetImage().size_;
                oversized |= size.width_ > 16384 || size.height_ > 16384;
                if (slots
                        .try_emplace(
                            owner->PixelBytes().data(), static_cast<unsigned>(slots.size()))
                        .second) {
                    packed.images_.push_back(owner);
                }
            }
        };
        for (const auto& draw : draws) {
            if (stop.stop_requested()) {
                return false;
            }
            const auto& material = draw.Material();
            collect(material.map_);
            if (const auto* surface = material.Surface()) {
                collect(surface->normal_map_);
                if (Emission(draw) != glm::vec3{}) {
                    collect(surface->emissive_map_);
                }
            }
            if (const auto* standard = material.Standard()) {
                collect(standard->metallic_roughness_map_);
                if (TraceAnisotropy(*standard) < 0.f) {
                    collect(standard->anisotropy_map_);
                }
                if (standard->closures_) {
                    for (const auto& mask : standard->closures_->masks_) {
                        collect(mask);
                    }
                }
            } else if (const auto* phong = material.Phong()) {
                collect(phong->specular_map_);
            }
            if (oversized || slots.size() > textureLimit) {
                packed.images_.clear();
                break;
            }
        }
    }
    const bool                                      indexed = !packed.images_.empty();
    std::size_t                                     count   = first;
    std::unordered_map<const Texture*, std::size_t> offsets;
    std::array<std::size_t, 4>                      channels{};
    bool                                            normals{}, lights{};
    bool authoredTangents = (scene.geometry_fields_ & kUvTangentFields) != 0;
    if (!first || first > kRecordLimit) {
        return false;
    }
    for (std::size_t i = 0; i < draws.size(); ++i) {
        if ((i & 1023u) == 0 && stop.stop_requested()) {
            return false;
        }
        const auto& draw     = draws[i];
        const auto* surface  = draw.Material().Surface();
        const auto* normal   = surface ? surface->normal_map_.get() : nullptr;
        const auto* specular = ParametersMap(draw);
        const bool  emissive = Emission(draw) != glm::vec3{};
        const auto* color    = draw.Material().map_.get();
        if (!RegisterMap(color, offsets, count, channels, indexed) ||
            !RegisterMap(normal, offsets, count, channels, indexed) ||
            !RegisterMap(specular, offsets, count, channels, indexed) ||
            !RegisterMap(
                emissive ? surface->emissive_map_.get() : nullptr,
                offsets,
                count,
                channels,
                indexed)) {
            return false;
        }
        if (color) {
            packed.materials_[5 * i + 3].w = float(offsets.at(color));
        }
        const auto* standard = draw.Material().Standard();
        const bool  angular  = standard && standard->view_response_;
        const auto* set      = standard ? standard->closures_.get() : nullptr;
        const float stretch  = standard && !set ? TraceAnisotropy(*standard) : 0.f;
        if (normal || specular || emissive || angular || set || stretch != 0.f) {
            if (stretch < 0.f) {
                authoredTangents = true;
                if (!RegisterMap(
                        standard->anisotropy_map_.get(), offsets, count, channels, indexed)) {
                    return false;
                }
            }
            const auto  prefix = std::size_t(stretch != 0.f);
            std::size_t rows   = prefix + 6 + (angular ? standard->view_response_->TraceRows() : 0);
            if (set) {
                for (const auto& mask : set->masks_) {
                    if (!RegisterMap(mask.get(), offsets, count, channels, indexed)) {
                        return false;
                    }
                }
                for (const auto& leaf : set->leaves_) {
                    rows += 1 + (leaf.program_ ? leaf.program_->Rows().size() : 0);
                }
            }
            if (rows >= kRecordLimit || count > kRecordLimit - rows ||
                draws.size() >= kRecordLimit) {
                return false;
            }
            packed.materials_[5 * i + 4].w = float(count + prefix);
            count += rows;
            normals |= normal != nullptr;
            lights |= emissive;
        }
    }
    /**
     * Each active plane is indexed by the same vertex IDs as the geometry.
     * Reconstruct positions from the already deformed triangles, including skinning.
     */
    const auto vertices = scene.vertices_.size();
    if (scene.geometry_fields_ & kPrimaryUvFields) {
        channels[0] = 1;
    }
    for (auto& channel : channels) {
        if (channel) {
            channel = count;
            count += vertices;
        }
    }
    /*
     * Tangents and the face-constant island value share one optional
     * attribute plane. Curvature uses the free normal component.
     */
    const auto generatedBase = count;
    const auto islandCount =
        (scene.geometry_fields_ & kIslandField) ? scene.mesh_topology_.size() : 0;
    const auto generatedCount = std::max(islandCount, scene.generated_tangents_.size());
    count += generatedCount;
    const auto restBase = count;
    count += scene.rest_positions_.size();
    const auto tangentBase = count;
    count += normals || authoredTangents ? vertices : 0;
    /*
     * Wireframe shares the position plane with normal maps and emitters.
     * The program receives its offset only in the device upload.
     */
    const bool wires        = (scene.geometry_fields_ & kWireframeField) != 0;
    const auto positionBase = count;
    count += normals || lights || wires ? vertices : 0;
    if (count > kRecordLimit) {
        return false;
    }
    const auto emitters = lights ? TraceEmitters{scene, stop} : TraceEmitters{};
    const auto entries  = emitters.Entries();
    if (entries.size() > kRecordLimit - count || stop.stop_requested()) {
        return false;
    }
    packed.vertices_.resize(count + entries.size());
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
        if (i < generatedCount) {
            const auto axis =
                i < scene.generated_tangents_.size() ? scene.generated_tangents_[i] : glm::vec3{};
            const auto island                   = i < islandCount ? scene.mesh_topology_[i].y : 0.f;
            packed.vertices_[generatedBase + i] = {axis, island};
        }
        if (i < scene.rest_positions_.size()) {
            packed.vertices_[restBase + i] = {scene.rest_positions_[i], 0.f};
        }
        if (normals || authoredTangents) {
            packed.vertices_[tangentBase + i] = {vertex.tangent_, vertex.tangent_sign_};
        }
    }
    if (normals || lights || wires) {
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
                           (map->ColorSpace() == TextureColorSpace::SRGB ? 32u : 0u) |
                           (map->IsRgba16f() ? 64u : 0u);
        auto* block = packed.vertices_.data() + offset;
        block[0]    = {
            float(size.width_),
            float(size.height_),
            float(channels[map->Coordinates().channel_]),
            float(flags)};
        block[1]         = {uv[0], uv[1], uv[2], 0};
        block[2]         = {uv[4], uv[5], uv[6], 0};
        const auto bytes = map->PixelBytes();
        if (indexed) {
            block[1].w = static_cast<float>(slots.at(bytes.data()));
        } else {
            std::memcpy(block + 3, bytes.data(), bytes.size());
        }
    }
    /**
     * The auxiliary block stores material maps, frame offsets, radiance and an
     * optional inverse transpose for object-space normal maps.
     */
    const auto bindGeometry = [&](glm::vec4& instruction, unsigned binding) {
        /*
         * Geometry selectors have no second register operand. Relocate
         * this spare immediate in the upload only, keeping the original
         * shader program reusable across scenes and material instances.
         */
        const auto control = static_cast<unsigned>(instruction.x);
        if ((control & kSvmOpMask) != unsigned(SvmOp::GEOMETRY)) {
            return;
        }
        if (instruction.y == 15.f && instruction.z != 0.f) {
            instruction.w = float(positionBase);
        } else if (instruction.y == 31.f) {
            /*
             * Use a standard attribute-plane lookup on every device.
             * The original axis is an immediate in the range zero to two.
             */
            instruction.y = 21.f + instruction.z;
            instruction.z = float(restBase);
        } else if (instruction.y >= 27.f && instruction.y <= 30.f) {
            /*
             * Reuse the four-component attribute lookup and the tangent
             * stream already used for normal maps and anisotropy.
             */
            instruction.y -= 6.f;
            instruction.z = float(tangentBase);
        } else if (instruction.y == 25.f || instruction.y == 26.f) {
            /*
             * The path kernels already interpolate a float4 attribute
             * plane. Relocate U and V to its first two components, using
             * the same buffer as texture sampling without a color lookup.
             */
            instruction.y -= 4.f;
            instruction.z = float(channels[0]);
        } else if (instruction.y >= 21.f) {
            /*
             * Resolve names once on upload. The color plane immediately
             * follows the vertex normals. Missing attributes use the
             * distance-independent zero instruction with the same destination.
             */
            if (binding < 2 || (instruction.z != 0 && unsigned(instruction.z) + 2 != binding)) {
                instruction = {
                    float((control & ~kSvmOpMask) | unsigned(SvmOp::QUADRATIC)), 0, 0, 0};
            } else {
                instruction.z = float(vertices);
            }
        } else if (instruction.y >= 16.f && instruction.y != 19.f) {
            instruction.z = float(generatedBase);
        }
    };
    std::size_t leafBase = scene.draws_.size();
    const auto  address  = [&](const Texture* map) { return map ? float(offsets.at(map)) : 0.0f; };
    for (std::size_t i = 0; i < draws.size(); ++i) {
        if ((i & 1023u) == 0 && stop.stop_requested()) {
            return false;
        }
        const auto offset = std::size_t(packed.materials_[5 * i + 4].w);
        if (!offset) {
            continue;
        }
        const auto& draw    = draws[i];
        const auto& surface = *draw.Material().Surface();
        const auto* normal  = surface.normal_map_.get();
        auto*       block   = packed.vertices_.data() + offset;
        block[3].w          = 0.f;
        block[0]            = {
            address(normal),
            /*
             * Map addresses are strictly positive. A negative value selects a packed
             * roughness and metalness pair instead of the Phong specular multiplier.
             */
            (draw.Material().Standard() ? -1.f : 1.f) * address(ParametersMap(draw)),
            surface.normal_scale_.x_,
            surface.normal_scale_.y_};
        block[1] = {
            float(tangentBase),
            float(positionBase),
            normal ? static_cast<float>(surface.normal_map_space_) : 0.f,
            0};
        /**
         * A singular model cannot transform normals. Leave the inverse transpose
         * zeroed so the device retains the unperturbed surface normal.
         */
        if (normal && surface.normal_map_space_ == NormalMapSpace::OBJECT) {
            const glm::mat3 model{draw.model_};
            if (glm::determinant(model) != 0) {
                const auto matrix = glm::inverseTranspose(model);
                for (unsigned column = 0; column < 3; ++column) {
                    block[3 + column] = {matrix[column], 0};
                }
            }
        } else if (normal && normal->Coordinates().channel_ != 0) {
            block[1].x = 0;
        }
        if (const auto* standard = draw.Material().Standard(); standard && standard->closures_) {
            /*
             * A root has no normal map of its own. Its unused matrix starts
             * with the contiguous leaf range. Only the uploaded copy of a
             * program contains device-specific mask addresses.
             */
            const auto& set  = *standard->closures_;
            const auto  size = set.leaves_.size();
            block[3]         = {float(leafBase), float(size), 0, 0};
            leafBase += size;
            auto cursor = 6 + size;
            for (std::size_t j = 0; j < size; ++j) {
                const auto& leaf = set.leaves_[j];
                const auto  code =
                    leaf.program_ ? leaf.program_->Rows() : std::span<const glm::vec4>{};
                block[6 + j] = {leaf.weight_, float(cursor), float(code.size()), 0};
                for (auto row : code) {
                    if ((unsigned(row.x) & kSvmOpMask) == unsigned(SvmOp::MASK)) {
                        row.y = address(set.masks_.at(unsigned(row.y)).get());
                    }
                    bindGeometry(row, draw.color_binding_);
                    block[cursor++] = row;
                }
            }
        } else if (standard) {
            /*
             * The inverse-transpose columns use XYZ only. Point the first W
             * at an optional prefix so all older map and SVM offsets stay fixed.
             * XYZ select the frame plane, signed width and angle in radians.
             */
            if (const auto stretch = TraceAnisotropy(*standard); stretch != 0.f) {
                block[3].w = float(offset - 1);
                block[-1]  = {
                    float(stretch > 0 ? generatedBase : tangentBase),
                    stretch,
                    standard->anisotropy_rotation_,
                    stretch < 0 ? address(standard->anisotropy_map_.get()) : 0.f};
            }
            if (standard->view_response_) {
                const auto&          response = *standard->view_response_;
                std::span<glm::vec4> rows{block + 6, response.TraceRows()};
                response.PackTrace(rows);
                if (generatedCount || wires ||
                    (scene.geometry_fields_ & (kVertexColorFields | kPrimaryUvFields |
                                               kUvTangentFields | kRestPositionField))) {
                    for (auto& instruction : rows.subspan(ViewResponse::COUNT * 3)) {
                        bindGeometry(instruction, draw.color_binding_);
                    }
                }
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
