/**
 * @file op-shrink-wrap.cc
 * @brief Projects an immutable surface through a local BVH and publishes one checked edit.
 */

#include "op.h"

#include "base/math/nearest.h"
#include "base/parallel/parallel.h"
#include "bvh/box-tree.h"
#include "bvh/ray-triangle.h"
#include "surface/algorithms/intersections.h"
#include "surface/algorithms/normals.h"
#include "tessellation/tess.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace XOS::TS::Surface::DeformationOps {

#ifdef TS_HAS_BVH
namespace {

using Vec = glm::dvec3;
using XOS::TS::Detail::Bounds;
using XOS::TS::Detail::BoxTree;

/**
 * @brief Computes the signed clearance along the original query or the target normal.
 * @param p Original source position.
 * @param hit Closest surface point or ray hit.
 * @param normal Oriented target normal, interpolated for above-surface placement.
 * @param options Requested offset and side constraints.
 * @return Unweighted target position, or the original when the constraint already holds.
 */
Vec Snap(const Vec& p, const Vec& hit, const Vec& normal, const ShrinkWrapOptions& options) {
    const double offset = options.offset_;
    if (options.mode_ == ShrinkMode::ABOVE_SURFACE) {
        return hit + offset * normal;
    }

    /*
     * Inside and outside constrain only points on the wrong side or within the
     * clearance. The two surface modes snap unconditionally.
     */
    const auto   delta    = p - hit;
    const auto   distance = glm::length(delta);
    const double side     = glm::dot(delta, normal) < 0 ? -1 : 1;
    const bool clamp = options.mode_ == ShrinkMode::INSIDE || options.mode_ == ShrinkMode::OUTSIDE;
    const double requested = options.mode_ == ShrinkMode::INSIDE       ? -1
                             : options.mode_ == ShrinkMode::ON_SURFACE ? side
                                                                       : 1;
    if (distance < std::numeric_limits<float>::epsilon()) {
        if (options.mode_ == ShrinkMode::ON_SURFACE || (clamp && offset <= 0)) {
            return hit;
        }
        return hit + requested * offset * normal;
    }
    if (clamp && requested * side * distance >= offset) {
        return p;
    }

    /*
     * The direction of an almost zero separation is unstable. Blend toward
     * the oriented normal near the hit before applying the signed clearance.
     */
    auto         outward = delta * (side / distance);
    const double threshold =
        1e-4 * (std::abs(offset) + std::abs(hit.x) + std::abs(hit.y) + std::abs(hit.z));
    if (distance < threshold) {
        outward = glm::mix(normal, outward, distance / threshold);
    }
    return hit + (requested * offset) * outward;
}

/**
 * @brief Owns immutable target coordinates and search data shared by all projection tasks.
 */
class Target final {
public:

    /**
     * @brief Indexes only live primitives, retaining physical slots for normal interpolation.
     * @param mesh Checked target surface in the same space as the source.
     * @param options Select point or triangle primitives and normal requirements.
     * @return False if a polygon cannot be triangulated completely.
     */
    bool Build(const Mesh& mesh, const ShrinkWrapOptions& options) {
        if (!mesh.FacesCount() || mesh.VerticesSize() > UINT32_MAX || !mesh.IsManifoldSurface()) {
            return false;
        }

        const bool vertices = options.method_ == ShrinkMethod::NEAREST_VERTEX;
        const bool smooth   = !vertices && options.mode_ == ShrinkMode::ABOVE_SURFACE;
        points_.resize(mesh.VerticesSize());
        if (smooth) {
            normals_.resize(points_.size());
        }
        std::vector<Bounds> boxes;
        boxes.reserve(vertices ? mesh.VerticesCount() : mesh.FacesCount());
        for (auto v : mesh.Vertices()) {
            const auto id = v.Index();
            points_[id]   = ToGLM(mesh.GetPosition(v));
            if (smooth) {
                normals_[id] = ToGLM(VertexNormal(mesh, v));
            }
            if (vertices) {
                vertices_.push_back(static_cast<uint32_t>(id));
                boxes.emplace_back().Extend(points_[id]);
            }
        }
        if (vertices) {
            tree_.Build(boxes);
            return true;
        }

        /*
         * Materialize only triangle indices. Reorient projected n-gons using
         * the original face normal before evaluating side constraints.
         */
        Tess                  tess(glm::value_ptr(points_.front()));
        std::vector<uint32_t> ring;
        triangles_.reserve(mesh.FacesCount());
        for (auto f : mesh.Faces()) {
            ring.clear();
            for (auto v : mesh.Vertices(f)) {
                ring.push_back(static_cast<uint32_t>(v.Index()));
            }
            if (ring.size() == 3) {
                triangles_.push_back({ring[0], ring[1], ring[2]});
                continue;
            }
            if (ring.size() < 3) {
                return false;
            }
            tess.Subdivision(ring.data(), ring.size(), TriangulationMode::CHECKED);
            if (tess.TrianglesCount() != ring.size() - 2) {
                return false;
            }
            const Vec faceNormal(ToGLM(FaceNormal(mesh, f)));
            for (auto tri : tess.Triangles()) {
                const Vec a(points_[tri[0]]), b(points_[tri[1]]), c(points_[tri[2]]);
                if (glm::dot(glm::cross(b - a, c - a), faceNormal) < 0) {
                    std::swap(tri[1], tri[2]);
                }
                triangles_.push_back(tri);
            }
        }
        if (triangles_.size() > UINT32_MAX) {
            return false;
        }
        boxes.resize(triangles_.size());
        for (size_t i = 0; i < triangles_.size(); ++i) {
            for (auto vertex : triangles_[i]) {
                boxes[i].Extend(points_[vertex]);
            }
        }
        tree_.Build(boxes);
        return true;
    }

    /**
     * @brief Queries the tree without modifying any shared scratch memory.
     * @param point Source coordinate.
     * @param axis Unit projection direction or zero for nearest searches.
     * @param options Projection and offset settings.
     * @return Unweighted destination, preserving the input on a missed ray.
     */
    Vec Project(const Vec& point, const Vec& axis, const ShrinkWrapOptions& options) const {
        const bool       ray       = options.method_ == ShrinkMethod::PROJECT;
        constexpr double kMiss     = std::numeric_limits<double>::infinity();
        double           limit     = ray && options.limit_ > 0 ? options.limit_ : kMiss;
        uint32_t         primitive = UINT32_MAX;
        Vec              hit       = point;

        /*
         * The nearest-point score is squared distance. Rays use a linear
         * parameter so the same bound can prune both signed directions.
         */
        const auto search = [&](const Vec& direction) {
            tree_.Search(
                limit,
                [&](const Bounds& box) {
                    return ray ? box.Entry(point, direction) : box.DistanceSquared(point);
                },
                [&](uint32_t id) {
                    Vec    candidate;
                    double score;
                    if (!vertices_.empty()) {
                        candidate = points_[vertices_[id]];
                        score     = Math::Nearest::Squared(point - candidate);
                    } else {
                        const auto& tri = triangles_[id];
                        const Vec   a(points_[tri[0]]), b(points_[tri[1]]), c(points_[tri[2]]);
                        if (ray) {
                            score = XOS::TS::Detail::RayTriangle(point, direction, a, b, c);
                            if (!std::isfinite(score)) {
                                return;
                            }
                            candidate = point + score * direction;
                        } else {
                            candidate = Math::Nearest::OnTriangle(point, a, b, c);
                            score     = Math::Nearest::Squared(point - candidate);
                        }
                    }
                    if (score < limit || (score == limit && id < primitive)) {
                        hit       = candidate;
                        limit     = score;
                        primitive = id;
                    }
                });
        };
        if (!ray || options.positive_) {
            search(axis);
        }
        if (ray && options.negative_) {
            search(-axis);
        }
        if (primitive == UINT32_MAX) {
            return point;
        }
        if (!vertices_.empty()) {
            return limit > std::numeric_limits<float>::epsilon()
                       ? hit + (point - hit) * (options.offset_ / std::sqrt(limit))
                       : hit;
        }
        if (options.mode_ == ShrinkMode::ON_SURFACE && options.offset_ == 0) {
            return hit;
        }

        /*
         * Barycentric interpolation follows the original target vertex slots
         * even when deleted slots leave gaps in the mesh.
         */
        const auto& tri = triangles_[primitive];
        const Vec   a(points_[tri[0]]), b(points_[tri[1]]), c(points_[tri[2]]);
        const auto  area    = glm::cross(b - a, c - a);
        const auto  squared = glm::dot(area, area);
        if (!(squared > 0)) {
            return point;
        }
        auto normal = area / std::sqrt(squared);
        if (!normals_.empty()) {
            const auto u      = glm::dot(glm::cross(b - hit, c - hit), area) / squared;
            const auto v      = glm::dot(glm::cross(c - hit, a - hit), area) / squared;
            const auto smooth = u * Vec(normals_[tri[0]]) + v * Vec(normals_[tri[1]]) +
                                (1 - u - v) * Vec(normals_[tri[2]]);
            if (glm::dot(smooth, smooth) > 0) {
                normal = glm::normalize(smooth);
            }
        }
        return Snap(point, hit, normal, options);
    }

private:

    /**
     * @brief Acceleration structure for the selected target primitives.
     */
    BoxTree tree_;

    /**
     * @brief Target positions and optional smooth normals indexed by vertex slot.
     */
    std::vector<glm::vec3> points_, normals_;

    /**
     * @brief Live point slots used only in nearest-vertex mode.
     */
    std::vector<uint32_t> vertices_;

    /**
     * @brief Ordered triangles for surface and ray queries.
     */
    std::vector<std::array<uint32_t, 3>> triangles_;
};

}
#endif

/**
 * @brief Applies the default nearest-surface policy to a previously bound mesh.
 * @return False if no target was bound or the candidate was rejected.
 */
bool OP::ShrinkWrap() {
    return shrink_target_ && ShrinkWrap(*shrink_target_);
}

/**
 * @brief Evaluates a weighted projection in parallel and commits a checked snapshot.
 * @param target Immutable target in the same space as the edited surface.
 * @param options Search, offset and optional weight controls.
 * @return False for invalid settings, unavailable BVH or a nonmanifold result.
 */
bool OP::ShrinkWrap(const Mesh& target, const ShrinkWrapOptions& options) {
#ifndef TS_HAS_BVH
    static_cast<void>(target);
    static_cast<void>(options);
    return false;
#else
    if (!mesh_ || mesh_.get() == &target || !mesh_->FacesCount() ||
        !std::isfinite(options.offset_) || !std::isfinite(options.limit_) || options.limit_ < 0 ||
        (!options.weights_.empty() && options.weights_.size() != mesh_->VerticesSize()) ||
        options.method_ < ShrinkMethod::NEAREST_SURFACE ||
        options.method_ > ShrinkMethod::NEAREST_VERTEX || options.mode_ < ShrinkMode::ON_SURFACE ||
        options.mode_ > ShrinkMode::ABOVE_SURFACE) {
        return false;
    }
    const Vec axis(options.axis_);
    if (!std::isfinite(glm::dot(axis, axis)) ||
        (options.method_ == ShrinkMethod::PROJECT && !options.positive_ && !options.negative_)) {
        return false;
    }
    for (float weight : options.weights_) {
        if (!(weight >= 0 && weight <= 1)) {
            return false;
        }
    }
    Target surface;
    if (!mesh_->IsManifoldSurface() || !surface.Build(target, options)) {
        return false;
    }

    /*
     * Geometry and weights remain read-only while workers run. Publishing in
     * vertex order afterwards prevents concurrent writes into shared COW pages.
     */
    const Mesh&            source = *mesh_;
    std::vector<glm::vec3> moved(source.VerticesSize());
    Base::ParallelFor(moved.size(), 512, [&](size_t i) {
        const Vertex vertex(i);
        if (!source.Available(vertex)) {
            return;
        }
        const Vec    point(ToGLM(source.GetPosition(vertex)));
        const double weight = options.weights_.empty() ? 1
                              : options.invert_        ? 1 - options.weights_[i]
                                                       : options.weights_[i];
        Vec          direction(0);
        if (options.method_ == ShrinkMethod::PROJECT) {
            direction = axis == Vec(0) ? Vec(ToGLM(VertexNormal(source, vertex))) : axis;
            if (glm::dot(direction, direction) > 0) {
                direction = glm::normalize(direction);
            }
        }
        moved[i] = weight == 0
                       ? point
                       : glm::mix(point, surface.Project(point, direction, options), weight);
    });

    auto candidate = source.MakeSnapshot();
    bool changed   = false;
    for (auto v : source.Vertices()) {
        const auto& p = moved[v.Index()];
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            return false;
        }
        if (p != ToGLM(source.GetPosition(v))) {
            candidate->SetPosition(v, Point(p.x, p.y, p.z));
            changed = true;
        }
    }
    if (!changed) {
        return true;
    }
    if (source.GetFaceProperty<Normal>("f:normal")) {
        FaceNormals(*candidate);
    }
    if (source.GetVertexProperty<Normal>("v:normal")) {
        VertexNormals(*candidate);
    }
    if (!IsManifoldWithoutIntersections(*candidate)) {
        return false;
    }
    *mesh_ = *candidate;
    return true;
#endif
}

}
