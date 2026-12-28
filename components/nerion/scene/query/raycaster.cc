/**
 * @file raycaster.cc
 * @brief CPU point picking over the scene tree, with optional oneTBB triangle work.
 */

#include "raycaster.h"

#include "raycast-index.h"
#include "../../../../common/threading/parallel.h"
#include "../../adapter/draw-pose.h"
#include "../../core/parallel-work.h"
#include "../../renderable/batched-mesh.h"
#include "../../renderable/instanced-mesh.h"
#include "../../renderable/line.h"
#include "../../renderable/line-2.h"
#include "../../renderable/points.h"
#include "../../renderable/sprite.h"
#include "../../renderable/sprite-transform.h"
#include "../../renderable/control-state.h"
#include "../camera/projection.h"
#include "../joint-palette-cache.h"
#include "../lod.h"
#include "../object-transform.h"

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion {
namespace {

/**
 * @brief Convert a public XYZ tuple into double precision for intersection math.
 * @param vector Source renderer coordinate.
 * @return Vector with the same components.
 */
[[nodiscard]] glm::dvec3 ToDouble(Vec3 vector) noexcept {
    return {vector.x_, vector.y_, vector.z_};
}

/**
 * @brief Return an intersection coordinate in the renderer's public units.
 * @param vector Internal position or unit direction.
 * @return Public XYZ value.
 */
[[nodiscard]] Vec3 ToPublic(const glm::dvec3& vector) noexcept {
    return {float(vector.x), float(vector.y), float(vector.z)};
}

/**
 * @brief Test a conservative local box without changing the ray's world-distance parameter.
 * @param bounds Geometry range in local coordinates.
 * @param origin Ray origin transformed into local coordinates.
 * @param direction World unit ray transformed as a local direction without renormalization.
 * @param lower Minimum accepted world distance.
 * @param upper Maximum accepted world distance.
 * @return True when the ray interval overlaps the geometry.
 */
[[nodiscard]] bool HitsBox(
    const GeometryBounds& bounds,
    const glm::dvec3&     origin,
    const glm::dvec3&     direction,
    double                lower,
    double                upper) noexcept {
    const auto low  = ToDouble(bounds.minimum_);
    const auto high = ToDouble(bounds.maximum_);
    for (unsigned axis = 0; axis < 3; ++axis) {
        if (direction[axis] == 0) {
            if (origin[axis] < low[axis] || origin[axis] > high[axis]) {
                return false;
            }
            continue;
        }
        const auto a = (low[axis] - origin[axis]) / direction[axis];
        const auto b = (high[axis] - origin[axis]) / direction[axis];
        lower        = std::max(lower, std::min(a, b));
        upper        = std::min(upper, std::max(a, b));
        if (lower > upper) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Resolve authored positions when a morph or joint palette is active.
 * @param geometry Geometry containing canonical relative targets and optional joint influences.
 * @param weights Effective per-object or per-instance morph weights.
 * @param palette Joint transforms in mesh-local coordinates.
 * @param points Use the compact point source instead of interleaved mesh vertices.
 * @return Deformed local positions, or an empty vector for undeformed data.
 */
[[nodiscard]] std::vector<glm::dvec3> Deform(
    const Geometry&                 geometry,
    std::span<const float>          weights,
    std::span<const Detail::Matrix> palette,
    bool                            points = false) {
    const auto               targets     = geometry.MorphTargets();
    const auto               targetCount = std::min(weights.size(), targets.size());
    std::vector<std::size_t> active;
    for (std::size_t i = 0; i < targetCount; ++i) {
        if (weights[i] != 0 && !targets[i].positions_.empty()) {
            active.push_back(i);
        }
    }
    if (active.empty() && palette.empty()) {
        return {};
    }
    const auto              vertices      = geometry.Vertices();
    const auto              pointVertices = geometry.PointVertices();
    const auto              skin          = geometry.SkinVertices();
    std::vector<glm::dvec3> positions(points ? pointVertices.size() : vertices.size());
    const auto              evaluate = [&](std::size_t begin, std::size_t end) {
        for (auto i = begin; i < end; ++i) {
            auto value = ToDouble(points ? pointVertices[i].position_ : vertices[i].position_);
            for (const auto target : active) {
                value += double(weights[target]) * ToDouble(targets[target].positions_[i]);
            }
            if (!palette.empty() && i < skin.size()) {
                glm::dvec3 transformed{};
                for (unsigned lane = 0; lane < 4; ++lane) {
                    const auto joint = static_cast<std::size_t>(skin[i].joints_[lane]);
                    if (joint < palette.size() && skin[i].weights_[lane] != 0) {
                        const auto p = glm::dmat4{palette[joint]} * glm::dvec4{value, 1};
                        transformed += double(skin[i].weights_[lane]) * glm::dvec3{p};
                    }
                }
                value = transformed;
            }
            positions[i] = value;
        }
    };
    if (positions.size() >= 4096) {
        Detail::ParallelForRanges(std::size_t{0}, positions.size(), 2048, evaluate);
    } else {
        evaluate(0, positions.size());
    }
    return positions;
}

/**
 * @brief Carry a borrowed node, its optional owner and the validated world transform.
 */
struct Candidate {
    /**
     * @brief Drawable node resolved during traversal.
     */
    const Object3D* node_;

    /**
     * @brief Optional scene ownership forwarded to every hit on this node.
     */
    std::shared_ptr<const Object3D> owner_;

    /**
     * @brief World transform measured once when the candidate enters the query.
     */
    glm::mat4 world_;

    /**
     * @brief Borrow one private shape for a batch query while keeping its public node.
     */
    const InstancedMesh* group_{};

    /**
     * @brief Map compacted draw slots to public batch IDs for the duration of this query.
     */
    std::span<const std::size_t> ids_{};
};

/**
 * @brief Run one ray with the caller's independent layers, thresholds and distance bounds.
 */
class Query final {
public:

    /**
     * @brief Freeze the public ray configuration before reading the scene tree.
     * @param caster Source ray and query settings.
     * @param camera Optional projection copied for sprites, LOD and screen-sized handles.
     */
    Query(const Raycaster& caster, const std::optional<Detail::CameraViewport>& camera)
        : caster_(caster),
          origin_(ToDouble(caster.Origin())),
          direction_(glm::normalize(ToDouble(caster.Direction()))),
          camera_(camera ? &*camera : nullptr),
          camera_eye_(camera ? ToDouble(camera->pose_.eye_) : origin_),
          camera_zoom_(camera ? camera->zoom_ : 1),
          orthographic_(camera && camera->orthographic_) {
        if (camera) {
            /*
             * One snapshot supplies both the billboard basis and the picked control.
             */
            const auto* cameraPose = &camera->pose_;
            const auto forward = glm::normalize(ToDouble(cameraPose->forward_));
            const auto right   = glm::normalize(glm::cross(forward, ToDouble(cameraPose->up_)));
            const auto up      = glm::cross(right, forward);
            // Build from the normalized axes without losing a short aim at a distant eye.
            view_ = Detail::Matrix{
                {float(right.x), float(up.x), float(-forward.x), 0},
                {float(right.y), float(up.y), float(-forward.y), 0},
                {float(right.z), float(up.z), float(-forward.z), 0},
                {float(-glm::dot(right, camera_eye_)),
                 float(-glm::dot(up, camera_eye_)),
                 float(glm::dot(forward, camera_eye_)),
                 1}
            };
        }
        if (!(caster_.near_ >= 0 && std::isfinite(caster_.near_) &&
              caster_.far_ >= caster_.near_) ||
            !(caster_.line_threshold_ >= 0 && std::isfinite(caster_.line_threshold_)) ||
            !(caster_.point_threshold_ >= 0 && std::isfinite(caster_.point_threshold_))) {
            throw std::invalid_argument("Ray query distance limits and thresholds are invalid");
        }
    }

    /**
     * @brief Collect candidate leaves in stable scene traversal order.
     * @param node Root or child to visit.
     * @param owner Optional owning reference for results hitting this node.
     * @param parentWorld Parent model matrix.
     * @param recursive Include the node's subtrees when true.
     */
    void Add(
        const Object3D&                        node,
        const std::shared_ptr<const Object3D>& owner,
        const glm::mat4&                       parentWorld,
        bool                                   recursive) {
        if (caster_.visible_only_ && !node.visible_) {
            return;
        }
        const auto world = parentWorld * Detail::LocalTransform(node);
        if (caster_.layers_.Test(node.layers_) &&
            (dynamic_cast<const Mesh*>(&node) || dynamic_cast<const Line*>(&node) ||
             dynamic_cast<const Line2*>(&node) || dynamic_cast<const Points*>(&node) ||
             (view_ && dynamic_cast<const Sprite*>(&node)) ||
             (camera_ && camera_->size_.x_ > 0 && dynamic_cast<const EditorControl*>(&node)))) {
            candidates_.push_back({&node, owner, world});
        } else if (const auto* batch = dynamic_cast<const BatchedMesh*>(&node);
                   batch && caster_.layers_.Test(node.layers_)) {
            /*
             * A batch is a single drawable even in a non-recursive pick.
             */
            batch->ForEachGroup([&](const InstancedMesh& mesh, auto ids) {
                candidates_.push_back({&node, owner, world, &mesh, ids});
            });
        }
        if (recursive) {
            const auto*     lod      = dynamic_cast<const LOD*>(&node);
            const auto      levels   = lod ? lod->Levels() : std::span<const LodLevel>{};
            const Object3D* selected = nullptr;
            if (!levels.empty()) {
                const auto distance =
                    glm::length(glm::dvec3{world[3]} - camera_eye_) / camera_zoom_;
                selected = lod->auto_update_ ? lod->GetObjectForDistance(distance)
                                             : levels[lod->GetCurrentLevel()].object_;
            }
            for (const auto& child : node.Children()) {
                // Keep ordinary children and just the selected detail alternative.
                if (!selected || child.get() == selected ||
                    std::ranges::find(levels, child.get(), &LodLevel::object_) == levels.end()) {
                    Add(*child, child, world, true);
                }
            }
        }
    }

    /**
     * @brief Evaluate candidates and sort intersections by ascending world distance.
     * @return One vector retaining the hit nodes independently of scene membership.
     */
    [[nodiscard]] std::vector<RayIntersection> Finish() const {
        std::vector<RayIntersection> hits;
        // Batch scene candidates in tree order, using the same collector as dense geometry.
        CollectRanges(
            0,
            candidates_.size(),
            candidate_batch_,
            true,
            hits,
            [&](std::size_t index, auto& output) { Intersect(candidates_[index], output); });
        std::stable_sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) {
            return a.distance_ < b.distance_;
        });
        return hits;
    }

    /**
     * @brief Preserve the first authored hit at equal distance without sorting all hits.
     * @param index Window-owned triangle cache borrowed until all workers have joined.
     * @return Nearest hit across candidate drawables, or no value on a miss.
     */
    [[nodiscard]] std::optional<RayIntersection> First(RaycastIndex& index) {
        index_ = &index;
        std::vector<RayIntersection> hits;
        std::optional<RayIntersection> best;
        for (const auto& candidate : candidates_) {
            hits.clear();
            Intersect(candidate, hits);
            for (auto& hit : hits) {
                if (!best || hit.distance_ < best->distance_) {
                    best = std::move(hit);
                }
            }
        }
        return best;
    }

private:

    /**
     * @brief Number of scene candidates grouped into a worker's chunk.
     */
    static constexpr std::size_t candidate_batch_ = 32;

    /**
     * @brief Suppress nested scheduling when the entire scene query is partitioned.
     */
    [[nodiscard]] bool ParallelWithinCandidate() const noexcept {
        return candidates_.size() < 2 * candidate_batch_;
    }

    /**
     * @brief Evaluate disjoint input ranges and merge their hits in authored order.
     * @param first First candidate or element.
     * @param count Number of positions to evaluate.
     * @param batch Number of positions supplied to one worker.
     * @param parallel Whether the surrounding work has left this range free to parallelize.
     * @param hits Output receiving all new results.
     * @param visit Function taking a source index and appending any hits to its output.
     */
    static void CollectRanges(
        std::size_t                   first,
        std::size_t                   count,
        std::size_t                   batch,
        bool                          parallel,
        std::vector<RayIntersection>& hits,
        const auto&                   visit) {
        if constexpr (Detail::kParallelWorkEnabled) {
            if (parallel && count >= 2 * batch) {
                const auto                                countChunks = 1 + (count - 1) / batch;
                std::vector<std::vector<RayIntersection>> chunks(countChunks);
                Detail::ParallelFor(std::size_t{0}, countChunks, [&](std::size_t chunk) {
                    const auto begin = chunk * batch;
                    const auto end   = begin + std::min(count - begin, batch);
                    for (auto i = begin; i < end; ++i) {
                        visit(first + i, chunks[chunk]);
                    }
                });
                Merge(hits, chunks);
                return;
            }
        }
        // A serial build or small input writes directly into the caller's result vector.
        for (std::size_t i = 0; i < count; ++i) {
            visit(first + i, hits);
        }
    }

    /**
     * @brief Append results in source order regardless of which worker completed first.
     * @param hits Destination flattened list.
     * @param chunks Per-range intersection results.
     */
    static void Merge(
        std::vector<RayIntersection>&              hits,
        std::vector<std::vector<RayIntersection>>& chunks) {
        for (auto& chunk : chunks) {
            hits.insert(
                hits.end(),
                std::make_move_iterator(chunk.begin()),
                std::make_move_iterator(chunk.end()));
        }
    }

    /**
     * @brief Check that a hit falls inside the requested world-distance interval.
     * @param distance Parameter of the normalized world-space ray.
     * @return True for a finite hit inside the inclusive interval.
     */
    [[nodiscard]] bool Accept(double distance) const noexcept {
        return std::isfinite(distance) && distance >= caster_.near_ && distance <= caster_.far_;
    }

    /**
     * @brief Resolve the local frame and draw range for a mesh or one of its instances.
     * @param candidate Scene node and owner retained for reporting hits.
     * @param mesh Triangle mesh containing shared geometry.
     * @param model World transform of this mesh or instance.
     * @param weights Effective morph coefficients.
     * @param palette Optional skin palette of the source mesh.
     * @param instance Number of the active slot, or empty for an ordinary mesh.
     * @param hits Returned triangle intersections.
     */
    void IntersectMesh(
        const Candidate&                candidate,
        const Mesh&                     mesh,
        const glm::dmat4&               model,
        std::span<const float>          weights,
        std::span<const Detail::Matrix> palette,
        std::optional<std::size_t>      instance,
        std::vector<RayIntersection>&   hits) const {
        const auto& geometry    = *mesh.GetGeometry();
        const auto  determinant = glm::determinant(glm::dmat3{model});
        if (determinant == 0 || !std::isfinite(determinant)) {
            return;
        }
        const auto inverse   = glm::inverse(model);
        const auto rayOrigin = glm::dvec3{
            inverse * glm::dvec4{origin_, 1}
        };
        const auto rayDirection = glm::dvec3{
            inverse * glm::dvec4{direction_, 0}
        };
        // Reject against the source or conservative morph envelope before touching vertex data.
        const auto bounds =
            weights.empty() ? geometry.LocalBounds() : geometry.TriangleBoundsForMorph(weights);
        if (palette.empty() && bounds &&
            !HitsBox(*bounds, rayOrigin, rayDirection, caster_.near_, caster_.far_)) {
            return;
        }
        const auto vertices    = geometry.Vertices();
        const auto indices     = geometry.Indices();
        const auto alternateUv = geometry.SecondaryUvs();
        const auto draw        = geometry.GetDrawRange();
        const auto deformed    = Deform(geometry, weights, palette);
        const auto at          = [&](std::uint32_t i) { return indices.empty() ? i : indices[i]; };
        const auto position    = [&](std::uint32_t i) {
            return deformed.empty() ? ToDouble(vertices[i].position_) : deformed[i];
        };

        const auto intersectRange = [&](std::uint32_t       first,
                                        std::uint32_t       count,
                                        const MeshMaterial& material) {
            if ((caster_.visible_only_ && !material.visible_) || count < 3) {
                return;
            }
            const auto side      = material.Side();
            const auto triangles = count / 3;
            const auto record = [&](std::uint32_t triangle, std::vector<RayIntersection>& output) {
                const auto offset = first + triangle * 3;
                const auto a      = at(offset);
                const auto b      = at(offset + 1);
                const auto c      = at(offset + 2);
                const auto p      = position(a);
                const auto e1     = position(b) - p;
                const auto e2     = position(c) - p;
                const auto cross  = glm::cross(rayDirection, e2);
                const auto det    = glm::dot(e1, cross);
                // Degenerate and back-facing triangles can be rejected before any normalization.
                if (!std::isfinite(det) || det == 0 || (side == MaterialSide::FRONT && det < 0) ||
                    (side == MaterialSide::BACK && det > 0)) {
                    return;
                }
                const auto offsetOrigin = rayOrigin - p;
                const auto u            = glm::dot(offsetOrigin, cross) / det;
                if (u < 0 || u > 1) {
                    return;
                }
                const auto q        = glm::cross(offsetOrigin, e1);
                const auto v        = glm::dot(rayDirection, q) / det;
                const auto distance = glm::dot(e2, q) / det;
                if (v < 0 || u + v > 1 || !Accept(distance)) {
                    return;
                }
                // Only a potential hit needs the scale-relative test for grazing rays.
                const auto tolerance = 1e-12 * glm::length(e1) * glm::length(cross);
                if (!(std::abs(det) > tolerance)) {
                    return;
                }
                /*
                 * Each worker owns its output. Equal distances keep the first face,
                 * including hits exactly on a shared edge.
                 */
                if (index_ && !output.empty()) {
                    if (output.back().distance_ <= distance) {
                        return;
                    }
                    output.pop_back();
                }
                const auto w  = 1 - u - v;
                const auto uv = [&](Vec2 x, Vec2 y, Vec2 z) {
                    return Vec2{
                        float(w * x.x_ + u * y.x_ + v * z.x_),
                        float(w * x.y_ + u * y.y_ + v * z.y_)};
                };
                auto normal = w * ToDouble(vertices[a].normal_) +
                              u * ToDouble(vertices[b].normal_) + v * ToDouble(vertices[c].normal_);
                if (!deformed.empty() || glm::dot(normal, normal) == 0) {
                    normal = glm::cross(e1, e2);
                }
                normal = glm::normalize(glm::transpose(glm::dmat3{inverse}) * normal);
                if (glm::dot(normal, direction_) > 0) {
                    normal = -normal;
                }
                RayIntersection result{
                    .distance_     = distance,
                    .point_        = ToPublic(origin_ + distance * direction_),
                    .object_       = candidate.node_,
                    .object_owner_ = candidate.owner_,
                    .uv_           = uv(vertices[a].uv_, vertices[b].uv_, vertices[c].uv_),
                    .normal_       = ToPublic(normal),
                    .barycentric_  = ToPublic({w, u, v}),
                    .face_index_   = offset / 3u,
                    .instance_id_  = candidate.group_ ? std::nullopt : instance};
                if (candidate.group_ && instance) {
                    result.batch_id_ = candidate.ids_[*instance];
                }
                if (!alternateUv.empty()) {
                    result.uv1_ = uv(alternateUv[a][0], alternateUv[b][0], alternateUv[c][0]);
                }
                output.push_back(std::move(result));
            };
            /*
             * A skin or active morph can leave the static range bounds. Preserve
             * the full reference path for those cases and unaligned draw ranges.
             */
            if (index_ && deformed.empty() && first % 3 == 0 && triangles >= 4096) {
                const auto blocks = index_->Blocks(
                    mesh.GetGeometry(), first / 3, triangles, [&](const GeometryBounds& box) {
                        return HitsBox(box, rayOrigin, rayDirection, caster_.near_, caster_.far_);
                    });
                constexpr std::size_t kBatch = 32;
                const auto visit = [&](std::size_t begin, std::size_t end, auto& output) {
                    for (auto i = begin; i < end; ++i) {
                        const auto start = blocks[i] * RaycastIndex::block_size_;
                        const auto stop =
                            std::min(start + RaycastIndex::block_size_, first / 3 + triangles);
                        for (auto t = std::max(start, first / 3); t < stop; ++t) {
                            record(t - first / 3, output);
                        }
                    }
                };
                if (blocks.size() <= kBatch) {
                    visit(0, blocks.size(), hits);
                } else {
                    /*
                     * Spatially interleaved triangles may leave many ranges alive.
                     * Merge by block order, never by worker completion order.
                     */
                    std::vector<std::vector<RayIntersection>> chunks(
                        (blocks.size() + kBatch - 1) / kBatch);
                    Common::Threading::ParallelFor(
                        std::size_t{0}, chunks.size(), [&](std::size_t i) {
                            visit(i * kBatch, std::min(blocks.size(), (i + 1) * kBatch), chunks[i]);
                        });
                    Merge(hits, chunks);
                }
                return;
            }
            // Large meshes can partition their triangles, unless this is already an instance job.
            CollectRanges(0, triangles, 4096, ParallelWithinCandidate() && !instance, hits, record);
        };
        if (mesh.materials_.empty()) {
            intersectRange(draw.first_, draw.count_, mesh.GetMaterial().Published());
        } else {
            // Only authored material groups that overlap the active draw range define faces.
            for (const auto& group : geometry.Groups()) {
                if (group.material_index_ >= mesh.materials_.size()) {
                    continue;
                }
                const auto first = std::max(draw.first_, group.range_.first_);
                const auto end   = std::min(
                    std::uint64_t{draw.first_} + draw.count_,
                    std::uint64_t{group.range_.first_} + group.range_.count_);
                if (end > first) {
                    intersectRange(
                        first,
                        static_cast<std::uint32_t>(end - first),
                        mesh.materials_[group.material_index_].Published());
                }
            }
        }
    }

    /**
     * @brief Pick a point or segment within its configured world-space tolerance.
     * @param candidate Object providing the segment.
     * @param a First endpoint in world space.
     * @param b Second endpoint, equal to the first point for a point cloud.
     * @param index Source point or segment index.
     * @param threshold Maximum distance to the ray.
     * @param hits Vector receiving intersections.
     */
    void Segment(
        const Candidate&              candidate,
        glm::dvec3                    a,
        glm::dvec3                    b,
        std::size_t                   index,
        double                        threshold,
        std::vector<RayIntersection>& hits) const {
        const auto edge          = b - a;
        const auto end           = a - origin_;
        const auto along         = glm::dot(edge, direction_);
        const auto perpendicular = edge - along * direction_;
        const auto denominator   = glm::dot(perpendicular, perpendicular);
        double     part          = 0;
        if (denominator > 0) {
            part = std::clamp(-glm::dot(end, perpendicular) / denominator, 0.0, 1.0);
        } else if (along != 0) {
            // Collinear picks prefer the closest reachable point at the origin or an endpoint.
            const auto focus = -glm::dot(end, direction_) / along;
            part             = std::clamp(focus, 0.0, 1.0);
        }
        auto point    = a + part * edge;
        auto distance = glm::dot(point - origin_, direction_);
        if (distance < 0) {
            // Behind the ray origin, the shortest segment distance terminates at the origin.
            const auto length = glm::dot(edge, edge);
            if (length > 0) {
                part  = std::clamp(-glm::dot(end, edge) / length, 0.0, 1.0);
                point = a + part * edge;
            }
            distance = std::max(0.0, glm::dot(point - origin_, direction_));
        }
        const auto separation = glm::length(point - (origin_ + distance * direction_));
        if (Accept(distance) && separation <= threshold) {
            hits.push_back(
                {.distance_        = distance,
                 .point_           = ToPublic(point),
                 .object_          = candidate.node_,
                 .object_owner_    = candidate.owner_,
                 .index_           = index,
                 .distance_to_ray_ = separation});
        }
    }

    /**
     * @brief Test the actual camera-aligned sprite rectangle used by the color pass.
     * @param candidate Sprite node with its composed parent transform.
     * @param sprite Authored billboard settings.
     * @param hits Vector receiving at most one sprite hit.
     */
    void IntersectSprite(
        const Candidate&              candidate,
        const Sprite&                 sprite,
        std::vector<RayIntersection>& hits) const {
        if (!view_ || (caster_.visible_only_ && !sprite.material_.visible_)) {
            return;
        }
        const auto model = Detail::SpriteModel(sprite, candidate.world_, *view_, orthographic_);
        if (!model) {
            return;
        }
        const glm::dvec3 center{(*model)[3]};
        const glm::dvec3 normal{(*model)[2]};
        const auto       forward = glm::dot(normal, direction_);
        if (forward == 0) {
            return;
        }
        const auto distance = glm::dot(center - origin_, normal) / forward;
        if (!Accept(distance)) {
            return;
        }
        const auto       point = origin_ + distance * direction_;
        const auto       delta = point - center;
        const glm::dvec3 axisX{(*model)[0]};
        const glm::dvec3 axisY{(*model)[1]};
        const auto       u = glm::dot(delta, axisX) / glm::dot(axisX, axisX) + 0.5;
        const auto       v = 0.5 - glm::dot(delta, axisY) / glm::dot(axisY, axisY);
        if (u >= 0 && u <= 1 && v >= 0 && v <= 1) {
            hits.push_back({
                .distance_     = distance,
                .point_        = ToPublic(point),
                .object_       = candidate.node_,
                .object_owner_ = candidate.owner_,
                .uv_           = Vec2{float(u), float(v)},
                .normal_       = ToPublic(forward < 0 ? normal : -normal)
            });
        }
    }

    /**
     * @brief Select the intersection path matching the authored primitive.
     * @param candidate Mesh or auxiliary drawable and its world transform.
     * @param hits Vector receiving results in this drawable's original order.
     */
    void Intersect(const Candidate& candidate, std::vector<RayIntersection>& hits) const {
        const auto&      node = *candidate.node_;
        const glm::dmat4 world{candidate.world_};
        const auto       toWorld = [&](const glm::dvec3& p) {
            return glm::dvec3{
                world * glm::dvec4{p, 1}
            };
        };
        const auto weightsOf = [](const auto& renderable) {
            const auto& weights = renderable.GetMorphWeights();
            return weights ? weights->ResolvedValues() : std::span<const float>{};
        };
        if (const auto* mesh = candidate.group_ ? candidate.group_ : dynamic_cast<const Mesh*>(&node)) {
            Detail::JointPaletteCache captured;
            const auto                pose =
                mesh->skin_ ? captured.Capture(
                                  mesh->skin_.get(), candidate.world_, Detail::MorphInfluences{})
                                           : nullptr;
            const auto palette = pose ? pose->Palette() : std::span<const Detail::Matrix>{};
            if (const auto* instanced = dynamic_cast<const InstancedMesh*>(mesh)) {
                const auto slots = instanced->Instances();
                CollectRanges(
                    0,
                    slots.size(),
                    128,
                    ParallelWithinCandidate(),
                    hits,
                    [&](std::size_t i, auto& output) {
                        const auto placement =
                            world * glm::dmat4{glm::make_mat4(slots[i].matrix_.data())};
                        IntersectMesh(
                            candidate,
                            *mesh,
                            placement,
                            instanced->GetMorphAt(i),
                            palette,
                            i,
                            output);
                    });
            } else {
                IntersectMesh(candidate, *mesh, world, weightsOf(*mesh), palette, {}, hits);
            }
        } else if (const auto* sprite = dynamic_cast<const Sprite*>(&node)) {
            IntersectSprite(candidate, *sprite, hits);
        } else if (const auto* control = dynamic_cast<const EditorControl*>(&node);
                   control && camera_) {
            /*
             * Return a single semantic handle rather than a triangle from its
             * display mesh. The owning link and distance rules match other hits.
             */
            auto hit = Detail::ControlState::Intersect(*control, *camera_, caster_.GetRay());
            if (hit && Accept(hit->distance_)) {
                hit->object_owner_ = candidate.owner_;
                hits.push_back(std::move(*hit));
            }
        } else if (const auto* line = dynamic_cast<const Line*>(&node)) {
            const auto& geometry = *line->GetGeometry();
            const auto  vertices = geometry.Vertices();
            const auto  indices  = geometry.Indices();
            const auto  deformed = Deform(geometry, weightsOf(*line), {});
            const auto  range    = geometry.GetDrawRange();
            const auto  position = [&](std::uint32_t i) {
                const auto vertex = indices.empty() ? i : indices[i];
                return toWorld(
                    deformed.empty() ? ToDouble(vertices[vertex].position_) : deformed[vertex]);
            };
            const auto step   = geometry.Topology() == PrimitiveTopology::LINE_SEGMENTS ? 2u : 1u;
            const bool closes = geometry.Topology() == PrimitiveTopology::LINE_LOOP &&
                                range.first_ == 0 && range.count_ == geometry.DrawElementCount() &&
                                !indices.empty();
            const auto end = range.first_ + range.count_ + unsigned(closes);
            for (auto i = range.first_; i + 1 < end; i += step) {
                Segment(candidate, position(i), position(i + 1), i, caster_.line_threshold_, hits);
            }
        } else if (const auto* wide = dynamic_cast<const Line2*>(&node)) {
            const auto& geometry = *wide->GetGeometry();
            const auto  range    = geometry.GetDrawRange();
            const auto  segments = geometry.WideLineSegments();
            CollectRanges(
                range.first_,
                range.count_,
                4096,
                ParallelWithinCandidate(),
                hits,
                [&](std::size_t i, auto& output) {
                    const auto& segment = segments[i];
                    Segment(
                        candidate,
                        toWorld(ToDouble(segment.start_)),
                        toWorld(ToDouble(segment.end_)),
                        i,
                        caster_.line_threshold_,
                        output);
                });
        } else if (const auto* points = dynamic_cast<const Points*>(&node)) {
            const auto& geometry = *points->GetGeometry();
            const auto  source   = geometry.PointVertices();
            const auto  deformed = Deform(geometry, weightsOf(*points), {}, true);
            const auto  range    = geometry.GetDrawRange();
            CollectRanges(
                range.first_,
                range.count_,
                4096,
                ParallelWithinCandidate(),
                hits,
                [&](std::size_t i, auto& output) {
                    const auto p =
                        toWorld(deformed.empty() ? ToDouble(source[i].position_) : deformed[i]);
                    Segment(candidate, p, p, i, caster_.point_threshold_, output);
                });
        }
    }

    /**
     * @brief Configuration retained for the duration of the synchronous query.
     */
    const Raycaster& caster_;
    /**
     * @brief Non-null only for nearest-hit queries. Unfiltered queries keep all faces.
     */
    RaycastIndex* index_{};
    glm::dvec3       origin_;
    glm::dvec3       direction_;

    /**
     * @brief Camera-relative LOD inputs, falling back to the manual ray origin and unit zoom.
     */
    const Detail::CameraViewport* camera_;
    glm::dvec3                    camera_eye_;
    float      camera_zoom_;
    bool       orthographic_;

    /**
     * @brief View transform supplied only when the caller configured a camera.
     */
    std::optional<Detail::Matrix> view_;

    /**
     * @brief Collected drawables in reproducible traversal order.
     */
    std::vector<Candidate> candidates_;
};

/**
 * @brief Start collecting from an existing node while including its ancestors' transforms.
 * @param query Synchronous ray query under construction.
 * @param object Root of the selected traversal.
 * @param owner Optional owning node handle.
 * @param recursive Include descendants.
 */
void AddRoot(
    Query&                                 query,
    const Object3D&                        object,
    const std::shared_ptr<const Object3D>& owner,
    bool                                   recursive) {
    const auto* parent = object.Parent();
    const auto  world  = parent ? Detail::WorldTransform(*parent) : glm::mat4{1};
    query.Add(object, owner, world, recursive);
}

}  // namespace

/**
 * @brief Create a picking ray with distance bounds.
 * @param origin Finite origin in world coordinates.
 * @param direction Finite nonzero direction.
 * @param nearDistance Minimum pick distance.
 * @param farDistance Maximum pick distance.
 */
Raycaster::Raycaster(Vec3 origin, Vec3 direction, double nearDistance, double farDistance)
    : near_(nearDistance), far_(farDistance) {
    Set(origin, direction);
    if (!(near_ >= 0 && std::isfinite(near_) && far_ >= near_)) {
        throw std::invalid_argument("Ray picking distance bounds are invalid");
    }
}

/**
 * @brief Replace a query's world-space origin and direction.
 * @param origin Finite origin.
 * @param direction Finite nonzero direction.
 */
void Raycaster::Set(Vec3 origin, Vec3 direction) {
    ray_.Set(origin, direction);
    camera_.reset();
}

/**
 * @brief Project the viewport point onto a picking ray using the camera's current frustum.
 * @param coordinates Normalized device coordinates with +Y up.
 * @param camera Camera supplying pose and cropped projection bounds.
 * @param aspect Width divided by height of the selected View.
 */
void Raycaster::SetFromCamera(Vec2 coordinates, const Camera& camera, float aspect) {
    if (!(aspect > 0) || !std::isfinite(aspect) || !std::isfinite(coordinates.x_) ||
        !std::isfinite(coordinates.y_)) {
        throw std::invalid_argument("Ray camera coordinates and aspect must be finite");
    }
    const Detail::CameraViewport view{camera, aspect};
    const auto& pose    = view.pose_;
    const auto forward = glm::normalize(ToDouble(pose.forward_));
    const auto right   = glm::normalize(glm::cross(forward, ToDouble(pose.up_)));
    const auto up      = glm::cross(right, forward);
    const auto& bounds = view.bounds_;
    const auto x      = std::lerp(double(bounds[0]), double(bounds[1]), 0.5 * (1 + coordinates.x_));
    const auto y      = std::lerp(double(bounds[2]), double(bounds[3]), 0.5 * (1 + coordinates.y_));
    const auto offset = x * right + y * up;
    if (camera.IsOrthographic()) {
        // Parallel rays begin at the camera plane, so near_/far_ remain independent camera limits.
        Set(ToPublic(ToDouble(pose.eye_) + offset), ToPublic(forward));
    } else {
        Set(pose.eye_, ToPublic(offset + double(camera.NearPlane()) * forward));
    }
    camera_ = view;
}

/**
 * @brief Copy billboard and LOD camera state without modifying the world ray.
 * @param camera Camera supplying its current world pose and projection.
 */
void Raycaster::SetCamera(const Camera& camera) {
    camera_.emplace(camera, 1.0f);
}

/**
 * @brief Construct a ray while retaining logical dimensions for pixel-sized primitives.
 * @param coordinates Normalized camera position with positive Y up.
 * @param camera Camera defining the world ray.
 * @param viewport Positive logical dimensions.
 * @throws std::invalid_argument If a dimension or camera coordinate is invalid.
 */
void Raycaster::SetFromCamera(Vec2 coordinates, const Camera& camera, PixelSize viewport) {
    /*
     * An aspect alone cannot distinguish a thumbnail from a full-resolution view.
     */
    if (viewport.width_ <= 0 || viewport.height_ <= 0) {
        throw std::invalid_argument("Ray viewport must have positive dimensions");
    }
    SetFromCamera(coordinates, camera, float(viewport.width_) / viewport.height_);
    camera_->size_ = {float(viewport.width_), float(viewport.height_)};
}

/**
 * @brief Resolve projection metadata without changing the supplied ray.
 * @param camera Camera displaying the control.
 * @param viewport Positive logical dimensions.
 * @throws std::invalid_argument If either dimension is nonpositive.
 */
void Raycaster::SetCamera(const Camera& camera, PixelSize viewport) {
    /*
     * A minimized view has no well-defined pixel-to-ray mapping.
     */
    if (viewport.width_ <= 0 || viewport.height_ <= 0) {
        throw std::invalid_argument("Ray viewport must have positive dimensions");
    }
    camera_.emplace(camera, float(viewport.width_) / viewport.height_,
                    Vec2{float(viewport.width_), float(viewport.height_)});
}

/**
 * @brief Pick a borrowed object, usually the application's Scene root.
 * @param object Scene or Object3D to query.
 * @param recursive Whether to include its children.
 * @return Sorted hit data.
 */
std::vector<RayIntersection> Raycaster::IntersectObject(const Object3D& object, bool recursive)
    const {
    Query query{*this, camera_};
    AddRoot(query, object, {}, recursive);
    return query.Finish();
}

/**
 * @brief Query one subtree using its actual ancestor transforms and current layer mask.
 * @param object Borrowed subtree root, including all visible descendants.
 * @param index Local acceleration storage shared across queries.
 * @return First hit in stable distance order, if any.
 */
std::optional<RayIntersection> Raycaster::IntersectFirst(
    const Object3D& object,
    RaycastIndex&   index) const {
    Query query{*this, camera_};
    AddRoot(query, object, {}, true);
    return query.First(index);
}

/**
 * @brief Pick an owned node and keep it alive if it is hit.
 * @param object Owned root.
 * @param recursive Whether to include its children.
 * @return Sorted hit data.
 */
std::vector<RayIntersection> Raycaster::IntersectObject(
    const std::shared_ptr<const Object3D>& object,
    bool                                   recursive) const {
    Query query{*this, camera_};
    if (object) {
        AddRoot(query, *object, object, recursive);
    }
    return query.Finish();
}

/**
 * @brief Collect and sort hits across multiple scene subtrees.
 * @param objects Scene nodes in caller-supplied traversal order.
 * @param recursive Whether to include their children.
 * @return Sorted hit data retaining hit nodes.
 */
std::vector<RayIntersection> Raycaster::IntersectObjects(
    std::span<const std::shared_ptr<Object3D>> objects,
    bool                                       recursive) const {
    Query query{*this, camera_};
    for (const auto& object : objects) {
        if (object) {
            AddRoot(query, *object, object, recursive);
        }
    }
    return query.Finish();
}

}  // namespace XOS::Nerion
