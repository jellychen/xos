/**
 * @file emissive-lighting.cc
 * @brief Extracts world-space emitter triangles and bounded visibility geometry.
 */

#include "emissive-lighting.h"
#include "diffuse-bounces.h"
#include "emissive-volume.h"
#include "world-occluder-partitions.h"
#include "../../adapter/morph-deltas.h"
#include "../../adapter/raster-instance.h"
#include "../../adapter/shadow-plan.h"
#include "../../scene/mesh.h"
#include "../../scene/scene.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>
#include <numeric>
#include <optional>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Explicit work limits for the opaque view's optional world-space gather.
 */
constexpr std::size_t maxEmitters = 48, maxOccluderTriangles = 384, maxOccluderMeshes = 48;

/**
 * @brief Total triangle capacity and leaf width when dense blockers use spatial partitions.
 * @details Small draw packets retain their existing budget before dense draws are admitted.
 */
constexpr std::size_t kMaxVisibilityTriangles = 4096, kDenseLeafTriangles = 8;

/**
 * @brief Limit radiosity inputs while holding the total GPU source budget fixed.
 */
constexpr std::size_t maxDiffusePatches = 24;

/** @brief Reserve half the gather at most per approximated emitter. */
constexpr std::size_t kDenseSamples = maxEmitters / 2;

/**
 * @brief Lower and upper corners with the first triangle and inclusive count in W.
 */
using OccluderBounds = std::array<glm::vec4, 2>;

/**
 * @brief Pack a preorder bounding hierarchy. A missed internal node skips its whole subtree.
 * @param leaves Mesh bounds with triangle spans that stay fixed as leaves are reordered.
 * @param nodes Flat GPU records, two vec4 values per node.
 */
void PackVisibilityTree(std::span<OccluderBounds> leaves, std::vector<glm::vec4>& nodes) {
    if (leaves.size() == 1) {
        nodes.insert(nodes.end(), leaves.front().begin(), leaves.front().end());
        return;
    }
    glm::vec3 low{leaves.front()[0]};
    glm::vec3 high{leaves.front()[1]};
    for (const auto& bounds : leaves.subspan(1)) {
        low  = glm::min(low, glm::vec3(bounds[0]));
        high = glm::max(high, glm::vec3(bounds[1]));
    }
    const auto          extent = high - low;
    const glm::length_t axis   = extent.x >= extent.y && extent.x >= extent.z ? 0
                                 : extent.y >= extent.z                       ? 1
                                                                              : 2;
    const auto          middle = leaves.size() / 2;
    std::ranges::nth_element(leaves, leaves.begin() + middle, [&](const auto& a, const auto& b) {
        const float first  = std::midpoint(a[0][axis], a[1][axis]);
        const float second = std::midpoint(b[0][axis], b[1][axis]);
        return first != second ? first < second : a[0].w < b[0].w;
    });

    // W is negative only for a branch and encodes the first node after both children.
    const auto branch = nodes.size();
    nodes.emplace_back(low, 0);
    nodes.emplace_back(high, 0);
    PackVisibilityTree(leaves.first(middle), nodes);
    PackVisibilityTree(leaves.subspan(middle), nodes);
    nodes[branch].w = -static_cast<float>(nodes.size() / 2 + 1);
}

/**
 * @brief Borrow a draw's shared Phong or PBR parameters when present.
 * @param material Published camera material prior to world-space light extraction.
 */
const MeshLitParameters* EmitterSurface(const MeshMaterial& material) noexcept {
    const auto* standard = material.Standard();
    return standard ? static_cast<const MeshLitParameters*>(standard) : material.Phong();
}

/**
 * @brief Identify constant emissive radiance that the world-space gather can represent.
 * @param material Material whose color must be writable to emit.
 * @param surface Borrowed Phong or PBR parameters, or null for another shading model.
 * @return Nonnegative finite RGB when the material can emit.
 */
std::optional<glm::vec3> EmitterRadiance(
    const MeshMaterial&      material,
    const MeshLitParameters* surface) noexcept {
    // Textured emissive radiance is evaluated by the screen-space gather.
    if (!material.color_write_ || !surface || surface->emissive_map_) {
        return std::nullopt;
    }
    const auto& color    = surface->emissive_;
    const auto  radiance = glm::max(
        glm::vec3{color.r_, color.g_, color.b_} * surface->emissive_intensity_, glm::vec3{0});
    const auto intensity = std::max({radiance.r, radiance.g, radiance.b});
    if (!(intensity > 0) || !std::isfinite(intensity)) {
        return std::nullopt;
    }
    return radiance;
}

/**
 * @brief Find any authored emitter in a subtree before evaluating camera visibility.
 * @param node Scene item with optional mesh materials and children.
 * @return True if the subtree must be kept eligible for world-space light extraction.
 */
bool HasEmissiveMaterial(const Object3D& node) noexcept {
    const auto emits = [](const MeshMaterial& source) {
        const auto& material = source.Published();
        return EmitterRadiance(material, EmitterSurface(material)).has_value();
    };
    if (const auto* mesh = dynamic_cast<const Mesh*>(&node)) {
        // A material array supplies the geometry's groups instead of the scalar material.
        if (mesh->materials_.empty() ? emits(mesh->GetMaterial())
                                     : std::ranges::any_of(mesh->materials_, emits)) {
            return true;
        }
    }
    // LOD selection may retain a level with its local visibility disabled. Traverse the
    // authored tree conservatively and leave layer and visibility resolution to collection.
    return std::ranges::any_of(node.Children(), [](const auto& child) {
        return HasEmissiveMaterial(*child);
    });
}

/**
 * @brief Identify triangle draws with uniform opaque coverage for the world integral.
 * @param draw Recorded draw item to encode.
 * @param surface Lit material parameters, or null for the unlit path.
 * @return True when the visibility approximation can use full triangles.
 */
bool OpaqueTriangles(const Draw& draw, const MeshLitParameters* surface) noexcept {
    const auto& unlit = draw.Material().unlit_;
    // A wireframe has no triangle area for world-space radiance or occlusion.
    return !draw.environment_background_ && draw.Topology() == PrimitiveTopology::TRIANGLES &&
           draw.geometry_->LocalBounds() &&
           (surface ? !surface->displacement_map_ && surface->alpha_test_ <= 0
                    : unlit.alpha_mode_ != MeshBasicOptions::AlphaMode::MASK ||
                          unlit.alpha_cutoff_ <= 0);
}

/**
 * @brief Identify a surface that can act as a constant world-space radiator.
 * @param draw Recorded triangle draw.
 * @param surface Lit material parameters, or null for the unlit path.
 * @return True when the triangle positions and material require no pose evaluation.
 */
bool RigidOpaque(const Draw& draw, const MeshLitParameters* surface) noexcept {
    return draw.Palette().empty() && draw.Morph().empty() && OpaqueTriangles(draw, surface);
}

/**
 * @brief Check whether complete triangles represent the depth coverage of a draw.
 * @param draw Camera draw for an opaque, unmasked blocker.
 * @return True when the draw can write its full depth coverage.
 */
bool HasOpaqueVisibilityCoverage(const Draw& draw) noexcept {
    const auto& material = draw.Material();
    return draw.DepthWrite() && !material.Transparent() && !material.Transmissive() &&
           !draw.AlphaToCoverage() && !material.alpha_hash_;
}

/**
 * @brief Admit posed geometry when its full triangles can block world-space rays.
 * @param draw Recorded draw before camera-only pruning.
 * @param rigid Whether the packet uses base positions.
 * @return True for existing rigid blockers or deformed opaque depth-writing triangles.
 */
bool WorldOccluder(const Draw& draw, bool rigid) noexcept {
    // Ordinary draws keep the existing admission rules. Posed draws must cover every sample
    // represented by their triangles because the trace has no per-fragment coverage data.
    if (!rigid && !HasOpaqueVisibilityCoverage(draw)) {
        return false;
    }
    return OpaqueTriangles(draw, draw.Material().Surface());
}

/**
 * @brief Return the number of indexed or expanded triangles in a draw.
 * @param draw Recorded draw item to encode.
 * @return Number of triangles represented by the supplied geometry.
 */
std::size_t TriangleCount(const Draw& draw) noexcept {
    return draw.NativeRange().count_ / 3;
}

/**
 * @brief Evaluate the current world-space position of one referenced vertex.
 * @tparam Deformed Whether the draw carries active Morph or skin inputs.
 * @param draw Immutable geometry, model matrix and recorded pose for the current packet.
 * @param vertex Index into the original vertex stream.
 * @param morphs Active positional target streams in shader order.
 * @param palette Captured mesh-space joint transforms, or empty without a skin.
 * @return Vertex position after the same deformation sequence as camera rasterization.
 */
template <bool Deformed>
glm::vec3 WorldPosition(const Draw& draw, std::size_t vertex, const PositionMorphs& morphs,
                        std::span<const Matrix> palette) {
    const auto& p = draw.geometry_->Vertices()[vertex].position_;
    glm::vec3 position{p.x_, p.y_, p.z_};
    if constexpr (Deformed) {
        for (const auto& [deltas, weight] : morphs) {
            const auto& delta = deltas[vertex];
            position += glm::vec3{delta.x_, delta.y_, delta.z_} * weight;
        }
        const auto skin = draw.geometry_->SkinVertices();
        if (!palette.empty() && !skin.empty()) {
            const auto& influence = skin[vertex];
            Matrix      matrix{0};
            // Collection validates all matrix lookups. Match the shader's blend order.
            for (std::size_t lane = 0; lane < influence.weights_.size(); ++lane) {
                matrix += palette[static_cast<std::size_t>(influence.joints_[lane])] *
                          influence.weights_[lane];
            }
            position = glm::vec3{matrix * glm::vec4{position, 1}};
        }
    }
    return glm::vec3{draw.model_ * glm::vec4{position, 1}};
}

/**
 * @brief Apply the recorded morphs, then skinning, then the world transform at each corner.
 * @tparam Deformed Whether to evaluate pose streams. Rigid draws use only their model matrix.
 * @param draw Recorded draw item to encode.
 * @param index Index of the selected item or resource.
 * @param morphs Active positional target streams, in shader order.
 * @param palette Captured mesh-space joint transforms, empty for an unskinned packet.
 * @return The three source vertices transformed into world space.
 */
template <bool Deformed = false>
std::array<glm::vec3, 3> WorldTriangle(
    const Draw& draw, std::size_t index, const PositionMorphs& morphs = {},
    std::span<const Matrix> palette = {}) {
    const auto               indices  = draw.geometry_->Indices();
    const auto               first    = draw.NativeRange().first_;
    std::array<glm::vec3, 3> points;
    for (std::size_t corner = 0; corner < points.size(); ++corner) {
        const auto offset = first + index * 3 + corner;
        const auto vertex = indices.empty() ? offset : indices[offset];
        points[corner] = WorldPosition<Deformed>(draw, vertex, morphs, palette);
    }
    return points;
}

/**
 * @brief Use a fixed set of equal-area samples for rigid lights larger than the exact budget.
 * @details Each sample lies on an original triangle. Fit a tangent disk as an equal-area
 * triangle so the gather keeps the original radiance and total area. Neither the displayed
 * mesh nor the ray tracer uses these records. Stratification is independent of the camera.
 * @param draw One opaque emitter whose complete range fits the visibility budget.
 * @param radiance Linear radiance of the uniform surface.
 * @param output Complete light records. No partial changes on invalid geometry.
 * @return Whether the light is represented and should be excluded from screen sampling.
 */
bool SampleDenseEmitter(const Draw& draw, glm::vec3 radiance, std::vector<glm::vec4>& output) {
    constexpr std::size_t samples = kDenseSamples;
    const auto            count   = TriangleCount(draw);
    if (count <= maxEmitters || count > kMaxVisibilityTriangles ||
        output.size() / 4 + samples > maxEmitters) {
        return false;
    }
    // Use world areas so a non-uniform object transform does not bias the distribution.
    std::array<double, kMaxVisibilityTriangles> cumulative;
    double                                      area = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const auto p = WorldTriangle(draw, i);
        area += 0.5 * glm::length(glm::cross(p[1] - p[0], p[2] - p[0]));
        cumulative[i] = area;
    }
    if (!(area > 0) || !std::isfinite(area)) {
        return false;
    }
    const bool reverse = (glm::determinant(glm::mat3{draw.model_}) < 0) !=
                         (draw.Material().Side() == MaterialSide::BACK);
    const float radius = float(std::sqrt(4 * area / (3 * std::sqrt(3.) * samples)));
    const auto  first  = output.size();
    for (std::size_t i = 0; i < samples; ++i) {
        // Vary the position inside each stratum to avoid locking to mesh rows.
        const double fraction = std::fmod(.5 + i * .618033988749895, 1.);
        const double target   = (i + fraction) * area / samples;
        const auto found = std::upper_bound(cumulative.begin(), cumulative.begin() + count, target);
        if (found == cumulative.begin() + count) {
            output.resize(first);
            return false;
        }
        const auto p      = WorldTriangle(draw, std::size_t(found - cumulative.begin()));
        const auto center = (p[0] + p[1] + p[2]) / 3.f;
        const auto normal = glm::normalize(glm::cross(p[1] - p[0], p[2] - p[0]));
        const auto u      = glm::normalize(p[1] - p[0]) * radius;
        const auto v      = glm::cross(normal, u) * (reverse ? -.8660254f : .8660254f);
        if (!std::isfinite(glm::dot(center, center) + glm::dot(v, v))) {
            output.resize(first);
            return false;
        }
        output.emplace_back(center + u, draw.Material().DoubleSided() ? 1.f : 0.f);
        output.emplace_back(center - .5f * u + v, 0.f);
        output.emplace_back(center - .5f * u - v, 0.f);
        output.emplace_back(radiance, 0.f);
    }
    return true;
}

/**
 * @brief Keep a contiguous bank of emissive surfaces inside the existing gather budget.
 * @param opaque Opaque draw list including emitters removed from screen-space transport.
 * @param emission Exact triangle prefix to replace only after validating the complete union.
 * @param sources Draw indices whose radiance is represented by the resulting volume list.
 */
void CompactEmitters(
    std::span<const Draw>     opaque,
    std::vector<glm::vec4>&   emission,
    std::vector<std::size_t>& sources) {
    /*
     * Keep the fallback bounded. Four closed volumes fill the exact GPU budget.
     * Separate meshes or more complex emitters keep their original triangle path.
     */
    constexpr std::size_t                capacity = 64;
    std::array<EmissiveVolume, capacity> volumes;
    std::array<std::size_t, capacity>    sourceIndices;
    std::size_t                          count = 0;
    glm::mat3                            basis{1.0f};
    glm::vec3                            origin{};
    for (std::size_t i = 0; i < opaque.size();) {
        const auto& draw     = opaque[i];
        const auto& material = draw.Material();
        const auto* surface  = EmitterSurface(material);
        const auto  radiance = EmitterRadiance(material, surface);
        if (!radiance || !RigidOpaque(draw, surface)) {
            i += RigidInstanceAdvance(draw, opaque.size() - i);
            continue;
        }
        if (count == capacity || TriangleCount(draw) != 12 || !material.DoubleSided() ||
            !HasOpaqueVisibilityCoverage(draw)) {
            return;
        }
        if (count == 0) {
            /*
             * A shared frame handles rotated groups while rejecting sheared volumes.
             */
            origin = glm::vec3{draw.model_[3]};
            for (int axis = 0; axis < 3; ++axis) {
                const glm::vec3 column{draw.model_[axis]};
                const auto      length = glm::length(column);
                if (!(length > 0.0f)) {
                    return;
                }
                basis[axis] = column / length;
            }
            if (std::abs(glm::dot(basis[0], basis[1])) > 1e-5f ||
                std::abs(glm::dot(basis[1], basis[2])) > 1e-5f ||
                std::abs(glm::dot(basis[0], basis[2])) > 1e-5f) {
                return;
            }
        }
        const auto                inverse = glm::transpose(basis);
        std::array<glm::vec3, 36> points;
        for (std::size_t triangle = 0; triangle < 12; ++triangle) {
            const auto vertices = WorldTriangle(draw, triangle);
            for (std::size_t k = 0; k < 3; ++k) {
                points[3 * triangle + k] = inverse * (vertices[k] - origin);
            }
        }
        if (!volumes[count].Fit(points)) {
            return;
        }
        volumes[count].radiance_ = *radiance;
        sourceIndices[count++]   = i++;
    }
    if (count <= maxEmitters / 12) {
        return;
    }

    /*
     * Prefer small adjacent regions. The two widths are proportional to the
     * coverage of the merged outer faces and weight radiance in linear space.
     */
    std::size_t active = count;
    while (active > maxEmitters / 12) {
        int         axis = -1;
        std::size_t left = 0, right = 0;
        float       width = std::numeric_limits<float>::infinity();
        for (std::size_t i = 0; i < active; ++i) {
            const auto& a = volumes[i];
            for (std::size_t j = i + 1; j < active; ++j) {
                const auto& b = volumes[j];
                const int   k = a.SharedFace(b);
                if (k < 0) {
                    continue;
                }
                const float span = (a.high_[k] - a.low_[k]) + (b.high_[k] - b.low_[k]);
                if (span < width) {
                    left  = i;
                    right = j;
                    width = span;
                    axis  = k;
                }
            }
        }
        if (axis < 0) {
            return;
        }
        auto&       a  = volumes[left];
        const auto& b  = volumes[right];
        a.radiance_    = glm::mix(a.radiance_, b.radiance_, (b.high_[axis] - b.low_[axis]) / width);
        a.low_         = glm::min(a.low_, b.low_);
        a.high_        = glm::max(a.high_, b.high_);
        volumes[right] = volumes[--active];
    }
    emission.clear();
    for (std::size_t i = 0; i < active; ++i) {
        volumes[i].Append(basis, origin, emission);
    }
    sources.assign(sourceIndices.begin(), sourceIndices.begin() + count);
}

/**
 * @brief Test whether all three corners can safely contribute to a packed leaf.
 * @param points Current world-space vertices after animation and placement.
 * @return True when every coordinate is finite.
 */
bool IsFiniteTriangle(const std::array<glm::vec3, 3>& points) noexcept {
    return std::ranges::all_of(points, [](const auto& point) {
        return std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z);
    });
}

/**
 * @brief Add complete dense draw ranges as small spatial leaves, using their current poses.
 * @param opaque Draw list before camera-only pruning.
 * @param partitions Owner of cached triangle order and compact vertex remaps.
 * @param nodes Packed subtrees. A miss can skip an entire dense mesh in one test.
 * @param triangles World-space triangle corners appended in leaf order.
 */
void AppendDenseOccluders(std::span<const Draw> opaque, WorldOccluderPartitions& partitions,
                          std::vector<glm::vec4>& nodes, std::vector<glm::vec4>& triangles) {
    std::vector<glm::vec3>      projected;
    std::vector<OccluderBounds> bounds;
    for (std::size_t index = 0; index < opaque.size();) {
        const auto& draw = opaque[index];
        const auto count = TriangleCount(draw);
        if (count <= maxOccluderTriangles || count > kMaxVisibilityTriangles - triangles.size() / 3 ||
            !HasOpaqueVisibilityCoverage(draw) || !OpaqueTriangles(draw, draw.Material().Surface())) {
            // Rejected rigid ranges share the same topology, size and coverage state.
            index += RigidInstanceAdvance(draw, opaque.size() - index);
            continue;
        }

        const auto [vertices, corners] = partitions.Access(draw);
        const auto palette = draw.Palette();
        const auto morphs = draw.Morph().empty() ? PositionMorphs{}
                                               : DecodePositionMorphs(*draw.geometry_, draw.Morph());
        const bool rigid = palette.empty() && morphs.empty();
        /*
         * Reuse rigid geometry after checking coverage and the triangle budget.
         * Animated vertices always need bounds rebuilt from their current pose.
         */
        if (rigid && partitions.RestoreRigid(draw, nodes, triangles)) {
            ++index;
            continue;
        }
        const auto nodeBase   = nodes.size();
        const auto cornerBase = triangles.size();
        bounds.clear();
        bounds.reserve((count + kDenseLeafTriangles - 1) / kDenseLeafTriangles);
        triangles.reserve(cornerBase + corners.size());
        projected.clear();
        projected.reserve(vertices.size());
        for (const auto vertex : vertices) {
            // Dense indexed meshes commonly reference a corner from six neighboring triangles.
            projected.push_back(rigid
                ? WorldPosition<false>(draw, vertex, morphs, palette)
                : WorldPosition<true>(draw, vertex, morphs, palette));
        }

        // The local partition controls only traversal order. Bounds come from the actual pose,
        // and holes or concave geometry are still decided by the exact triangle intersection.
        constexpr auto kCornersPerLeaf = kDenseLeafTriangles * 3;
        for (std::size_t first = 0; first < corners.size(); first += kCornersPerLeaf) {
            glm::vec3 low{std::numeric_limits<float>::infinity()};
            glm::vec3 high = -low;
            const auto begin = triangles.size() / 3;
            const auto last  = std::min(corners.size(), first + kCornersPerLeaf);
            for (std::size_t corner = first; corner < last; corner += 3) {
                const std::array points{projected[corners[corner]], projected[corners[corner + 1]],
                                        projected[corners[corner + 2]]};
                if (!IsFiniteTriangle(points)) {
                    continue;
                }
                for (const auto& point : points) {
                    low  = glm::min(low, point);
                    high = glm::max(high, point);
                    triangles.emplace_back(point, 0);
                }
            }
            const auto packedCount = triangles.size() / 3 - begin;
            if (packedCount) {
                bounds.push_back({glm::vec4{low, static_cast<float>(begin)},
                                  glm::vec4{high, static_cast<float>(packedCount)}});
            }
        }
        /*
         * Do not mix large room planes into the mesh's internal branches.
         * Local bounds let rays outside this mesh skip all of its triangles.
         */
        if (!bounds.empty()) {
            nodes.reserve(nodeBase + 4 * bounds.size() - 2);
            PackVisibilityTree(bounds, nodes);
            if (rigid) {
                partitions.RememberRigid(draw, nodes, triangles, nodeBase, cornerBase);
            }
        }
        ++index;
    }
}

/**
 * @brief Resolve a rigid opaque draw's spatially constant diffuse reflectance.
 * @param draw Recorded draw already admitted to the world-space visibility list.
 * @param includeBlack Whether a black surface needs a radiance record for specular visibility.
 * @return Linear Lambertian RGB when the material can be represented by one value.
 */
std::optional<glm::vec3> DiffuseReflectance(const Draw& draw, bool includeBlack = false) noexcept {
    const auto& material = draw.Material();
    const auto* standard = material.Standard();
    const auto* surface = material.Surface();
    // Mapped, translucent and deformed BRDFs remain on the screen-space path.
    if ((!standard && !material.Lambert()) || !surface || !material.color_write_ ||
        !draw.DepthWrite() || material.Transparent() || material.alpha_hash_ || material.map_ ||
        surface->normal_map_ || surface->bump_map_ || !draw.geometry_->Colors().empty()) {
        return std::nullopt;
    }
    glm::vec3 reflectance{material.color_.r_, material.color_.g_, material.color_.b_};
    if (!std::isfinite(reflectance.r) || !std::isfinite(reflectance.g) ||
        !std::isfinite(reflectance.b)) {
        return std::nullopt;
    }
    reflectance = glm::clamp(reflectance, glm::vec3{0}, glm::vec3{1});
    if (standard) {
        // Keep the passive diffuse fraction of a constant dielectric/metal blend.
        if (standard->metallic_roughness_map_ || standard->transmission_ != 0 ||
            standard->alpha_map_ || standard->clearcoat_ != 0 ||
            !std::isfinite(standard->metalness_) || !std::isfinite(standard->ior_) ||
            !std::isfinite(standard->specular_intensity_) || standard->ior_ <= 0) {
            return std::nullopt;
        }
        const float amplitude = 1 - 2 / (std::max(1.0f, standard->ior_) + 1);
        const float f0 = amplitude * amplitude * std::clamp(standard->specular_intensity_, 0.0f, 1.0f);
        reflectance *= (1 - std::clamp(standard->metalness_, 0.0f, 1.0f)) * (1 - f0);
    }
    if (!includeBlack && glm::dot(reflectance, reflectance) == 0) {
        return std::nullopt;
    }
    return reflectance;
}

/**
 * @brief Evaluate flat diffuse lighting with the packed raster light convention.
 * @param world Face center in world coordinates.
 * @param normal Unit surface normal oriented toward the reflective hemisphere.
 * @param reflectance Linear Lambertian surface response without the reciprocal of pi.
 * @param lighting View's ambient and punctual light block.
 * @param shadows Active atlas for a shadow-receiving material, or null when it ignores shadows.
 * @param rectangles Number of packed area lights supported by this surface's forward shader.
 * @return Linear outgoing RGB, or empty when the face needs shadow sampling.
 */
std::optional<glm::vec3> EvaluateReflectionRadiance(
    const glm::vec3&     world,
    const glm::vec3&     normal,
    const glm::vec3&     reflectance,
    const SceneLighting& lighting,
    const ShadowPlan*    shadows,
    unsigned             rectangles) noexcept {
    glm::vec3 irradiance{lighting.ambient_};
    if (lighting.ambient_.w > 0) {
        for (glm::length_t axis = 0; axis < 3; ++axis) {
            irradiance += glm::vec3{lighting.diffuse_gradient_[axis]} * normal[axis];
        }
        if (lighting.ambient_.w > 1) {
            const std::array weights{
                normal.x * normal.y,
                normal.y * normal.z,
                normal.z * normal.z,
                normal.x * normal.z,
                normal.x * normal.x - normal.y * normal.y};
            for (std::size_t i = 0; i < weights.size(); ++i) {
                irradiance += glm::vec3{lighting.diffuse_curvature_[i]} * weights[i];
            }
        }
    }

    /*
     * CPU fallback faces have no access to the GPU depth atlas. Estimate their
     * incident area light from the one-sided solid angle. Screen hits retain
     * the filtered shadow. The form factor already includes Lambert's 1/pi.
     */
    glm::vec3 area{0};
    for (unsigned offset = 0; offset < rectangles; ++offset) {
        const auto  index     = SceneLighting::capacity_ - 1 - offset;
        const auto& placement = lighting.lights_[index];
        const auto& energy    = lighting.energy_[index];
        const auto& axis      = lighting.cones_[index];
        const auto  center    = glm::vec3{placement} - world;
        const auto  width     = glm::vec3{placement.w, energy.w, axis.w};
        const auto  height    = glm::vec3{axis};
        if (glm::dot(glm::cross(width, height), center) > 0) {
            const auto a = center - width - height;
            const auto b = center + width - height;
            const auto c = center + width + height;
            const auto d = center - width + height;
            area += glm::vec3{energy} *
                    (DiffuseFormFactor({a, b, c}, normal) + DiffuseFormFactor({a, c, d}, normal));
        }
    }

    // Match the forward punctual lights' cosine, range window, cone and distance decay.
    for (unsigned index = 0; index < static_cast<unsigned>(lighting.camera_.w); ++index) {
        const auto& light  = lighting.lights_[index];
        const auto& energy = lighting.energy_[index];
        glm::vec3   direction{light};
        float       attenuation = 1;
        if (light.w >= 0) {
            const auto separation      = glm::vec3{light} - world;
            const auto squaredDistance = glm::dot(separation, separation);
            direction                  = separation / std::sqrt(std::max(squaredDistance, 1e-20f));
            if (light.w > 0) {
                const auto ratio = squaredDistance / (light.w * light.w);
                const auto edge  = std::clamp(1 - ratio * ratio, 0.0f, 1.0f);
                attenuation      = edge * edge;
            }
            if (energy.w > 0) {
                const auto& cone      = lighting.cones_[index];
                const auto  alignment = glm::dot(glm::vec3{cone}, -direction);
                attenuation *= energy.w > cone.w ? glm::smoothstep(cone.w, energy.w, alignment)
                                                 : float(alignment >= cone.w);
            }
            const auto decay = lighting.light_decay_[index / 4][index % 4];
            const auto distancePower =
                decay == 2   ? squaredDistance
                : decay == 0 ? 1.0f
                             : std::pow(std::max(squaredDistance, 1e-20f), 0.5f * decay);
            attenuation /= std::max(distancePower, 0.01f);
        }
        const auto weight = std::max(0.0f, glm::dot(normal, direction)) * attenuation;
        const auto tint   = glm::vec3{energy};
        if (weight > 0 && glm::dot(tint, tint) > 0) {
            /*
             * A shadowed point has unknown visibility off screen. Its uncertainty
             * must not discard the independently known rectangular illumination.
             */
            if (shadows && shadows->uniforms_.lights_[index].x != 0) {
                if (glm::dot(area, area) == 0) {
                    return std::nullopt;
                }
                continue;
            }
            irradiance += tint * weight;
        }
    }

    const auto result =
        glm::max((irradiance / std::numbers::pi_v<float> + area) * reflectance, glm::vec3{0});
    return std::isfinite(result.x) && std::isfinite(result.y) && std::isfinite(result.z)
               ? std::optional{result}
               : std::nullopt;
}

/**
 * @brief Capture one bounded list of diffuse faces for the world specular fallback.
 * @param opaque Opaque view packets before camera-only pruning.
 * @param lighting Lighting inputs and optional shadow plan for the active View.
 * @param budget Maximum number of oriented triangle records.
 * @param records Output radiance records, four vec4 values per triangle.
 */
void AppendLitReflectionSurfaces(
    std::span<const Draw>          opaque,
    const WorldReflectionLighting& lighting,
    std::size_t                    budget,
    std::vector<glm::vec4>&        records) {
    const float packed     = lighting.lighting_->environment_.w;
    const auto  rectangles = static_cast<unsigned>(packed < 0 ? -packed - 1 : packed);
    for (std::size_t index = 0; index < opaque.size() && records.size() / 4 < budget;) {
        const auto& draw        = opaque[index];
        const auto& material    = draw.Material();
        const auto  side        = material.Side();
        const auto  count       = TriangleCount(draw);
        const auto  reflectance = DiffuseReflectance(draw, true);
        const auto* surface     = material.Surface();
        const auto* lambert     = material.Lambert();
        const auto* standard    = material.Standard();
        // Baked textures and local environment blending can make a single face value misleading.
        const bool mapped =
            (surface && surface->emissive_map_) ||
            (lambert && (lambert->ao_map_ || lambert->light_map_ || lambert->env_map_)) ||
            (standard && (standard->ao_map_ || standard->diffuse_roughness_map_ ||
                          standard->diffuse_roughness_ != 0 || standard->iridescence_ != 0 ||
                          standard->sheen_color_.r_ != 0 || standard->sheen_color_.g_ != 0 ||
                          standard->sheen_color_.b_ != 0));
        if (!reflectance || count == 0 || count > budget - records.size() / 4 || mapped ||
            !RigidOpaque(draw, surface) || !HasOpaqueVisibilityCoverage(draw) ||
            EmitterRadiance(material, EmitterSurface(material))) {
            // All placements in a certified run share this material and triangle count.
            index += RigidInstanceAdvance(draw, opaque.size() - index);
            continue;
        }

        /*
         * Store one triangle for both hemispheres. The unused W components
         * carry the reverse radiance, so a ray needs only one intersection.
         */
        const bool  mirrored = glm::determinant(glm::mat3{draw.model_}) < 0;
        const bool  reverse  = mirrored != (side == MaterialSide::BACK);
        const auto* shadowPlan =
            draw.receive_shadow_ && material.ReceivesShadows() ? lighting.shadows_ : nullptr;
        for (std::size_t triangle = 0; triangle < count; ++triangle) {
            auto points = WorldTriangle(draw, triangle);
            if (reverse) {
                std::swap(points[1], points[2]);
            }
            const auto direction = glm::cross(points[1] - points[0], points[2] - points[0]);
            const auto squared   = glm::dot(direction, direction);
            if (!(squared > 0) || !std::isfinite(squared)) {
                continue;
            }
            const auto normal = direction / std::sqrt(squared);
            const auto center = (points[0] + points[1] + points[2]) / 3.0f;
            const auto evaluate = [&](const glm::vec3& direction) {
                return EvaluateReflectionRadiance(
                    center, direction, *reflectance, *lighting.lighting_,
                    shadowPlan, standard ? rectangles : 0);
            };
            const auto front = evaluate(normal);
            const auto back  = side == MaterialSide::DOUBLE ? evaluate(-normal) : std::nullopt;
            if (!front && !back) {
                continue;
            }
            /*
             * A shadow-dependent face can be unknown. Keep the opposite
             * face one-sided rather than synthesizing black on the missing side.
             */
            if (!front) {
                std::swap(points[1], points[2]);
            }
            const auto paired = front && back;
            records.emplace_back(points[0], paired ? -1.0f : 0.0f);
            records.emplace_back(points[1], paired ? back->r : 0.0f);
            records.emplace_back(points[2], paired ? back->g : 0.0f);
            records.emplace_back(front ? *front : *back, paired ? back->b : 0.0f);
        }
        ++index;
    }
}

}  // namespace

/**
 * @brief Verify whether frustum exclusion could discard a useful world-space emitter or blocker.
 * @param scene Source scene whose published surface materials determine possible emitters.
 * @return True when the collector must keep off-camera triangles for indirect lighting.
 */
bool MayHaveWorldEmitters(const Scene& scene) noexcept {
    // The scene override can make any compatible primitive emissive even if it was authored
    // with an unlit material. Check it before considering the original materials.
    if (scene.override_material_) {
        const auto& material = scene.override_material_->Published();
        if (EmitterRadiance(material, EmitterSurface(material))) {
            return true;
        }
    }
    return HasEmissiveMaterial(scene);
}

/**
 * @brief Detect a change to the GPU's emitter or visibility records before reprojection.
 * @param previous World lighting retained by the previous frame, or null.
 * @param current World lighting captured for the current frame, or null.
 * @return True when both visible triangle and blocker inputs are unchanged.
 */
bool SameWorldLighting(const EmissiveLighting* previous, const EmissiveLighting* current) noexcept {
    if (previous == current) {
        return true;
    }
    if (!previous || !current) {
        return false;
    }
    const auto oldRecords = previous->Packed();
    const auto newRecords = current->Packed();
    return oldRecords.size() == newRecords.size() &&
           (oldRecords.empty() || std::memcmp(
               oldRecords.data(), newRecords.data(), oldRecords.size_bytes()) == 0);
}

/**
 * @brief Compare diffuse emitters and blockers independently of specular-only light edits.
 * @param previous World lighting retained by the previous frame, or null.
 * @param current World lighting captured for the current frame, or null.
 * @return True when both records describe the same diffuse input.
 */
bool SameWorldDiffuseLighting(
    const EmissiveLighting* previous,
    const EmissiveLighting* current) noexcept {
    if (previous == current) {
        return true;
    }
    if (!previous || !current) {
        return false;
    }
    const auto oldRecords = previous->Packed();
    const auto newRecords = current->Packed();
    if (oldRecords.empty() || newRecords.empty()) {
        return oldRecords.empty() && newRecords.empty();
    }
    const auto oldHeader = oldRecords.front();
    const auto newHeader = newRecords.front();
    if (oldHeader.y != newHeader.y || oldHeader.z != newHeader.z) {
        return false;
    }
    const auto equal = [](std::span<const glm::vec4> first, std::span<const glm::vec4> second) {
        return first.size() == second.size() &&
               (first.empty() || std::memcmp(first.data(), second.data(), first.size_bytes()) == 0);
    };
    const auto diffuseWords = static_cast<std::size_t>(oldHeader.z) * 4;
    return equal(oldRecords.subspan(1, diffuseWords), newRecords.subspan(1, diffuseWords)) &&
           equal(
               oldRecords.subspan(1 + static_cast<std::size_t>(oldHeader.x) * 4),
               newRecords.subspan(1 + static_cast<std::size_t>(newHeader.x) * 4));
}

/**
 * @brief Collect emitters and visibility geometry, then optionally solve extra diffuse bounces.
 * @param opaque Opaque draws used to build the visibility inputs.
 * @param partitions Per-compositor cache for dense triangle ranges.
 * @param indirect Optional settings that bound the extra light paths retained in the frame.
 * @param reflections Emitter selection and optional scene light inputs for reflection proxies.
 */
EmissiveLighting::EmissiveLighting(
    std::span<const Draw>                  opaque,
    WorldOccluderPartitions&               partitions,
    const ScreenSpaceIndirectLightOptions* indirect,
    const WorldReflectionLighting&         reflections) {
    std::vector<glm::vec4> emission;

    // Remember a bounded number of dense candidates in the same traversal as the
    // exact emitters. Exact lights take priority regardless of scene order.
    struct Candidate {
        std::size_t index_;
        glm::vec3   radiance_;
    };

    std::array<Candidate, maxEmitters / kDenseSamples> candidates;
    std::size_t                                        candidateCount = 0;
    // Keep all triangles of each selected emitter together. Partially registering a mesh would
    // arbitrarily remove some of its light.
    for (std::size_t index = 0; (indirect || reflections.include_emitters_) &&
                                index < opaque.size() && emission.size() / 4 < maxEmitters;) {
        const auto& draw     = opaque[index];
        const auto& material = draw.Material();
        const auto* surface  = EmitterSurface(material);
        const auto  radiance = EmitterRadiance(material, surface);
        const auto  count    = TriangleCount(draw);
        if (indirect && indirect->sample_dense_emitters_ && radiance && count > maxEmitters &&
            count <= kMaxVisibilityTriangles && candidateCount < candidates.size() &&
            emission.size() / 4 + kDenseSamples <= maxEmitters && RigidOpaque(draw, surface) &&
            HasOpaqueVisibilityCoverage(draw)) {
            candidates[candidateCount++] = {index, *radiance};
            ++index;
            continue;
        }
        if (!radiance || count == 0 || count > maxEmitters - emission.size() / 4 ||
            !RigidOpaque(draw, surface)) {
            // A certified rigid range shares material, topology and pose eligibility. If its
            // first member cannot enter the integral, none of its continuations can either.
            index += RigidInstanceAdvance(draw, opaque.size() - index);
            continue;
        }
        const bool mirrored = glm::determinant(glm::mat3{draw.model_}) < 0;
        const bool reverse  = mirrored != (material.Side() == MaterialSide::BACK);
        const auto first    = emission.size();
        for (std::size_t triangle = 0; triangle < count; ++triangle) {
            auto points = WorldTriangle(draw, triangle);
            // Match the front-face winding used by the color pass under negative scale.
            if (reverse) {
                std::swap(points[1], points[2]);
            }
            const auto normal    = glm::cross(points[1] - points[0], points[2] - points[0]);
            const auto magnitude = glm::dot(normal, normal);
            if (!(magnitude > 0) || !std::isfinite(magnitude)) {
                continue;
            }
            emission.emplace_back(points[0], material.DoubleSided() ? 1.0f : 0.0f);
            emission.emplace_back(points[1], 0);
            emission.emplace_back(points[2], 0);
            emission.emplace_back(*radiance, 0);
        }
        if (emission.size() != first) {
            emitter_draws_.push_back(index);
        }
        // Eligible placements can differ in world position or contain degenerate triangles.
        // Advance individually so every accepted source uses its own geometry and budget.
        ++index;
    }
    /*
     * Do not scan a second time for ordinary lighting or partial budgets.
     * Only densely tiled high-quality emitters can benefit from consolidation.
     */
    if (indirect && indirect->refine_world_diffuse_patches_ &&
        emission.size() == maxEmitters * 4 && emitter_draws_.size() == maxEmitters / 12 &&
        emitter_draws_.back() + 1 < opaque.size()) {
        CompactEmitters(opaque, emission, emitter_draws_);
    }
    for (std::size_t i = 0; i < candidateCount; ++i) {
        const auto& [index, radiance] = candidates[i];
        if (SampleDenseEmitter(opaque[index], radiance, emission)) {
            // Source tagging walks draw IDs in order, independently of GPU record order.
            const auto at = std::ranges::lower_bound(emitter_draws_, index);
            emitter_draws_.insert(at, index);
        }
    }
    // Relays keep their existing diffuse budget. Specular-only records are appended once
    // they can share the same visibility hierarchy without entering the diffuse integral.
    const auto available  = maxEmitters - emission.size() / 4;
    const auto maxPatches = !emission.empty() && indirect && indirect->world_diffuse_bounces_ > 1
                                ? std::min(maxDiffusePatches, available)
                                : 0;
    std::vector<glm::vec4> litSurfaces;
    if (reflections.lighting_) {
        AppendLitReflectionSurfaces(opaque, reflections, available - maxPatches, litSurfaces);
    }
    if (emission.empty() && litSurfaces.empty()) {
        return;
    }

    // Only authored emitters define which patches can participate in diffuse relays.
    glm::vec3 minEmitter{std::numeric_limits<float>::infinity()};
    glm::vec3 maxEmitter{-minEmitter};
    for (std::size_t first = 0; first < emission.size(); first += 4) {
        for (std::size_t vertex = first; vertex < first + 3; ++vertex) {
            minEmitter = glm::min(minEmitter, glm::vec3{emission[vertex]});
            maxEmitter = glm::max(maxEmitter, glm::vec3{emission[vertex]});
        }
    }
    const float reach = maxPatches ? indirect->max_distance_ * (indirect->world_diffuse_bounces_ - 1) : 0;

    std::vector<OccluderBounds> bounds;
    std::vector<glm::vec4>      triangles;
    std::vector<DiffusePatch>   patches;
    patches.reserve(maxPatches);
    // Only revisit draws after the first eligible size or after the small budget is exhausted.
    std::size_t firstDense = opaque.size();
    std::size_t index = 0;
    // Bound each blocker with the actual world corners used by the visibility queries.
    while (index < opaque.size() && bounds.size() < maxOccluderMeshes &&
           triangles.size() / 3 < maxOccluderTriangles) {
        const auto& draw    = opaque[index];
        const auto  count   = TriangleCount(draw);
        const auto  morph   = draw.Morph();
        const auto  palette = draw.Palette();
        const bool  rigid   = morph.empty() && palette.empty();
        if (firstDense == opaque.size() && count > maxOccluderTriangles &&
            count <= kMaxVisibilityTriangles) {
            firstDense = index;
        }
        if (count == 0 || count > maxOccluderTriangles - triangles.size() / 3 ||
            !WorldOccluder(draw, rigid)) {
            // These eligibility checks are unchanged across a certified rigid range.
            index += RigidInstanceAdvance(draw, opaque.size() - index);
            continue;
        }
        auto       minimum = glm::vec3{std::numeric_limits<float>::infinity()};
        auto       maximum = -minimum;
        const auto first   = triangles.size() / 3;
        const auto side    = draw.Material().Side();
        const auto faces   = side == MaterialSide::DOUBLE ? 2u : 1u;
        const auto reflectance = rigid && count * faces <= maxPatches - patches.size()
            ? DiffuseReflectance(draw) : std::nullopt;
        const auto morphs = morph.empty() ? PositionMorphs{}
                                         : DecodePositionMorphs(*draw.geometry_, morph);
        const bool reverse = reflectance && ((glm::determinant(glm::mat3{draw.model_}) < 0) !=
                                              (side == MaterialSide::BACK));
        for (std::size_t triangle = 0; triangle < count; ++triangle) {
            auto points = rigid ? WorldTriangle(draw, triangle)
                                : WorldTriangle<true>(draw, triangle, morphs, palette);
            // Extreme pose weights can overflow. Never upload NaNs into the visibility tree.
            if (!rigid && !IsFiniteTriangle(points)) {
                continue;
            }
            for (const auto& point : points) {
                minimum = glm::min(minimum, point);
                maximum = glm::max(maximum, point);
                triangles.emplace_back(point, 0);
            }
            if (!reflectance) {
                continue;
            }
            const auto center = (points[0] + points[1] + points[2]) / 3.0f;
            const auto nearest = glm::clamp(center, minEmitter, maxEmitter);
            if (glm::dot(center - nearest, center - nearest) >= reach * reach) {
                continue;
            }
            if (reverse) {
                std::swap(points[1], points[2]);
            }
            const auto normal = glm::cross(points[1] - points[0], points[2] - points[0]);
            const float squared = glm::dot(normal, normal);
            if (squared > 0 && std::isfinite(squared)) {
                const auto direction = normal / std::sqrt(squared);
                patches.push_back({points, direction, *reflectance});
                if (side == MaterialSide::DOUBLE) {
                    // Each side has independent incoming irradiance and outgoing radiance.
                    std::swap(points[1], points[2]);
                    patches.push_back({points, -direction, *reflectance});
                }
            }
        }
        const auto packedCount = triangles.size() / 3 - first;
        if (packedCount) {
            bounds.push_back({glm::vec4(minimum, static_cast<float>(first)),
                              glm::vec4(maximum, static_cast<float>(packedCount))});
        }
        ++index;
    }
    // Small scenes avoid the cost of building and visiting branch nodes. The same shader
    // consumes their flat leaves and the hierarchy used for larger visibility lists.
    std::vector<glm::vec4> nodes;
    if (bounds.size() > 8) {
        nodes.reserve(4 * bounds.size() - 2);
        PackVisibilityTree(bounds, nodes);
    } else {
        nodes.reserve(2 * bounds.size());
        for (const auto& leaf : bounds) {
            nodes.insert(nodes.end(), leaf.begin(), leaf.end());
        }
    }
    AppendDenseOccluders(opaque.subspan(std::min(index, firstDense)), partitions, nodes, triangles);
    if (!patches.empty()) {
        AppendDiffuseBounces(
            emission,
            patches,
            nodes,
            triangles,
            indirect->max_distance_,
            indirect->world_diffuse_bounces_,
            indirect->refine_world_diffuse_patches_ ? maxPatches : patches.size());
    }
    const auto diffuseCount    = emission.size() / 4;
    const auto firstReflection = reflections.include_emitters_ ? 0u : diffuseCount;
    emission.insert(emission.end(), litSurfaces.begin(), litSurfaces.end());
    if (firstReflection < emission.size() / 4) {
        glm::vec3 low{std::numeric_limits<float>::infinity()};
        glm::vec3 high{-low};
        for (std::size_t base = firstReflection * 4; base < emission.size(); base += 4) {
            for (std::size_t vertex = base; vertex < base + 3; ++vertex) {
                low  = glm::min(low, glm::vec3{emission[vertex]});
                high = glm::max(high, glm::vec3{emission[vertex]});
            }
        }
        bounds_ = {
            glm::vec4{ low, 1},
            glm::vec4{high, firstReflection == diffuseCount ? 1.0f : 0.0f}
        };
    }
    // Triangle spans are relative to the triangle block, independent of the order of leaves.
    packed_.reserve(1 + emission.size() + nodes.size() + triangles.size());
    packed_.emplace_back(
        static_cast<float>(emission.size() / 4),
        static_cast<float>(nodes.size() / 2),
        static_cast<float>(diffuseCount),
        static_cast<float>(firstReflection));
    packed_.insert(packed_.end(), emission.begin(), emission.end());
    packed_.insert(packed_.end(), nodes.begin(), nodes.end());
    packed_.insert(packed_.end(), triangles.begin(), triangles.end());
}

/**
 * @brief Keep unaffected ranges available for batching after the emitter budget is applied.
 * @param opaque Packets in the same order and depth-writing prefix used during extraction.
 */
void EmissiveLighting::MarkSources(std::span<Draw> opaque) const noexcept {
    auto source = emitter_draws_.begin();
    for (std::size_t first = 0; first < opaque.size() && source != emitter_draws_.end();) {
        const auto end = first + RigidInstanceAdvance(opaque[first], opaque.size() - first);
        if (*source < end) {
            // A shared material can straddle the triangle budget. Retain the certified
            // subranges between its sources without allowing a batch to cross a source.
            do {
                const auto index = *source++;
                if (index != first) {
                    opaque[first].rigid_instance_run_ = static_cast<unsigned>(index - first);
                }
                opaque[index].world_emitter_      = true;
                opaque[index].rigid_instance_run_ = 0;
                first                             = index + 1;
            } while (source != emitter_draws_.end() && *source < end);

            if (first < end) {
                opaque[first].rigid_instance_run_ = static_cast<unsigned>(end - first);
            }
        }
        first = end;
    }
}

}  // namespace XOS::Nerion::Detail
