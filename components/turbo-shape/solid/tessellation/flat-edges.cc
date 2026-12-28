/**
 * @file flat-edges.cc
 * @brief Splits exact straight chords while preserving shared positions and UV seams.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "flat-edges.h"

#include "solid/query/face-surface.h"
#include "solid/topo/shell-audit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using Point            = glm::dvec3;
using Index            = std::uint32_t;
constexpr auto kAbsent = UINT32_MAX;

/**
 * @brief Records both uses of a welded edge and their shared position.
 */
struct Split {
    /**
     * @brief First directed attribute edge and source face.
     */
    Index a_, b_, face_;

    /**
     * @brief Required attribute vertices and number of eligible incident triangles.
     */
    unsigned cost_ = 1, uses_ = 1;

    /**
     * @brief First attribute midpoint or the missing index before placement.
     */
    Index middle_ = kAbsent;
};

/**
 * @brief Encodes an undirected pair of position indices.
 * @param a First welded vertex.
 * @param b Second welded vertex.
 * @return Order-independent key.
 */
std::uint64_t PairKey(Index a, Index b) noexcept {
    return (std::uint64_t(std::min(a, b)) << 32) | std::max(a, b);
}

/**
 * @brief Tests whether the support contains the whole chord to the reference angular tolerance.
 * @param s Analytic face in world coordinates.
 * @param a First position in world coordinates.
 * @param b Second position in world coordinates.
 * @return True for planar chords and straight cylinder or cone generators.
 */
bool Straight(const FaceSurface& s, Point a, Point b) noexcept {
    if (s.kind_ == FaceSurfaceKind::PLANE) {
        return true;
    }
    const bool cone = s.kind_ == FaceSurfaceKind::CONE;
    if (!cone && s.kind_ != FaceSurfaceKind::CYLINDER) {
        return false;
    }
    if (cone && !(std::abs(std::tan(s.half_angle_)) > 1.e-12)) {
        return false;
    }
    const auto x = cone ? a - s.origin_ : b - a, y = cone ? b - s.origin_ : s.axis_;
    const auto xx = glm::dot(x, x), yy = glm::dot(y, y);
    if (!(xx > (cone ? 1.e-24 : 0.) && yy > 1.e-24 && std::isfinite(xx) && std::isfinite(yy))) {
        return false;
    }
    const auto cross = glm::cross(x, y);
    return glm::dot(cross, cross) <= 1.e-12 * xx * yy;
}

/**
 * @brief Appends children in the parent's orientation and reference emission order.
 * @param v Original corners followed by AB, BC and CA midpoint indices.
 * @param face Source face inherited by every child.
 * @param triangles Destination connectivity.
 * @param labels Destination face numbers.
 */
void Children(
    const std::array<Index, 6>& v,
    Index                       face,
    std::vector<glm::uvec3>&    triangles,
    std::vector<Index>&         labels) {
    const auto append = [&](unsigned a, unsigned b, unsigned c) {
        triangles.emplace_back(v[a], v[b], v[c]);
        labels.push_back(face);
    };
    const unsigned mask =
        unsigned(v[3] != kAbsent) + 2 * unsigned(v[4] != kAbsent) + 4 * unsigned(v[5] != kAbsent);
    switch (mask) {
    case 0: append(0, 1, 2); break;
    case 1:
        append(0, 3, 2);
        append(3, 1, 2);
        break;
    case 2:
        append(0, 1, 4);
        append(0, 4, 2);
        break;
    case 3:
        append(0, 3, 2);
        append(3, 1, 4);
        append(3, 4, 2);
        break;
    case 4:
        append(0, 1, 5);
        append(5, 1, 2);
        break;
    case 5:
        append(0, 3, 5);
        append(3, 1, 2);
        append(3, 2, 5);
        break;
    case 6:
        append(0, 1, 4);
        append(0, 4, 5);
        append(5, 4, 2);
        break;
    case 7:
        append(0, 3, 5);
        append(3, 1, 4);
        append(5, 4, 2);
        append(3, 4, 5);
        break;
    }
}
}

/**
 * @brief Refines planar chords and straight rulings of a closed display mesh in up to five passes.
 * @param source Mesh from the same body with its original weld and face correspondence.
 * @param body Owning solid snapshot.
 * @param maxEdge Positive target edge length in model units.
 * @param maxVertices Total attribute vertex budget, including both sides of seams.
 * @return Refined closed mesh, or no value on no change, invalid input or failed validation.
 */
std::optional<RenderMesh> SubdivideFlatEdges(
    const RenderMesh& source,
    const Body&       body,
    double            maxEdge,
    std::size_t       maxVertices) {
    const auto n     = source.positions_.size();
    const auto limit = std::min<std::size_t>(maxVertices, kAbsent);
    if (!body || !source || n == 0 || n >= limit || !(maxEdge > 0. && std::isfinite(maxEdge)) ||
        source.normals_.size() != n || source.uvs_.size() != n || source.weld_.size() != n ||
        !std::isfinite(glm::length(source.origin_)) ||
        !(source.deviation_ >= 0. && std::isfinite(source.deviation_))) {
        return {};
    }
    const std::span<const Index> labels = source.triangle_faces_.empty()
                                              ? body.TriangleFaces()
                                              : std::span<const Index>(source.triangle_faces_);
    if (labels.empty() || labels.size() != source.triangles_.size()) {
        return {};
    }
    for (Index i = 0; i < n; ++i) {
        const auto id = source.weld_[i];
        if (id >= n || source.weld_[id] != id || source.positions_[i] != source.positions_[id] ||
            !std::isfinite(glm::length(Point(source.positions_[i]))) ||
            !std::isfinite(glm::length(glm::dvec2(source.uvs_[i]))) ||
            !(std::abs(glm::length(Point(source.normals_[i])) - 1.) <= 1.e-5)) {
            return {};
        }
    }
    std::optional<RenderMesh> result;
    /* Release refinement buffers before the geometric contact audit. */
    {
        std::vector<std::optional<FaceSurface>> surfaces;
        surfaces.reserve(body.Shell().faces_.size());
        for (std::size_t f = 0; f < body.Shell().faces_.size(); ++f) {
            surfaces.push_back(AnalyticFace(body, f));
        }
        const auto                               squared = maxEdge * maxEdge;
        std::unordered_map<std::uint64_t, Split> edges;
        std::vector<glm::uvec3>                  triangles;
        std::vector<Index>                       next;
        /* Pack the new points only once. Rounding after each pass changes later midpoints. */
        std::vector<Point> points, normals;
        const auto         position = [&](Index v) {
            return v < n ? Point(source.positions_[v]) : points[v - n];
        };
        const auto direction = [&](Index v) {
            return v < n ? Point(source.normals_[v]) : normals[v - n];
        };
        for (unsigned pass = 0; pass < 5; ++pass) {
            const auto& input = result ? *result : source;
            if (input.weld_.size() >= limit) {
                break;
            }
            const auto faces = pass ? std::span<const Index>(input.triangle_faces_) : labels;
            edges.clear();
            if (pass == 0) {
                edges.reserve(std::min(input.triangles_.size(), limit - n));
            }
            std::size_t remaining = limit - input.weld_.size(), splits = 0;
            for (std::size_t i = 0; i < faces.size(); ++i) {
                const auto face = faces[i];
                const auto t    = input.triangles_[i];
                if (face >= surfaces.size() || std::max({t.x, t.y, t.z}) >= input.weld_.size()) {
                    return {};
                }
                if (!surfaces[face]) {
                    continue;
                }
                for (unsigned j = 0; j < 3; ++j) {
                    const auto a = t[j], b = t[(j + 1) % 3];
                    const auto p = position(a), q = position(b);
                    if (glm::dot(q - p, q - p) <= squared ||
                        !Straight(*surfaces[face], input.origin_ + p, input.origin_ + q)) {
                        continue;
                    }
                    const auto key   = PairKey(input.weld_[a], input.weld_[b]);
                    auto [it, fresh] = edges.try_emplace(key, Split{a, b, face});
                    if (fresh) {
                        continue;
                    }
                    auto& split = it->second;
                    if (++split.uses_ != 2 || input.weld_[split.a_] != input.weld_[b]) {
                        return {};
                    }
                    if (split.a_ != b || split.b_ != a || split.face_ != face) {
                        split.cost_ = 2;
                    }
                    if (split.cost_ <= remaining) {
                        ++splits;
                    }
                }
            }
            if (!splits) {
                break;
            }
            if (!result) {
                result.emplace();
                result->origin_ = source.origin_;
                result->weld_   = source.weld_;
                result->uvs_    = source.uvs_;
                result->status_ = MeshStatus::SUCCESS;
            }
            auto&      mesh    = *result;
            const auto before  = mesh.weld_.size();
            const auto reserve = before + std::min(remaining, 2 * splits);
            points.reserve(reserve - n);
            normals.reserve(reserve - n);
            mesh.uvs_.reserve(reserve);
            mesh.weld_.reserve(reserve);
            triangles.clear();
            next.clear();
            triangles.reserve(faces.size() + 2 * splits);
            next.reserve(faces.size() + 2 * splits);

            const auto midpoint = [&](Index a, Index b) -> Index {
                const auto it = edges.find(PairKey(mesh.weld_[a], mesh.weld_[b]));
                if (it == edges.end() || it->second.uses_ != 2) {
                    return kAbsent;
                }
                auto& split = it->second;
                if (split.middle_ == kAbsent) {
                    /* Commit both sides together even if the opposite chart comes much later. */
                    if (remaining < split.cost_) {
                        return kAbsent;
                    }
                    remaining -= split.cost_;
                    split.middle_ = Index(mesh.weld_.size());
                } else if (split.cost_ == 1) {
                    return split.middle_;
                }
                const auto id     = Index(mesh.weld_.size());
                const auto p      = .5 * (position(a) + position(b));
                const auto normal = direction(a) + direction(b);
                const auto len    = glm::length(normal);
                points.push_back(p);
                normals.push_back(len > 1.e-12 ? normal / len : direction(a));
                mesh.uvs_.emplace_back(.5 * (glm::dvec2(mesh.uvs_[a]) + glm::dvec2(mesh.uvs_[b])));
                mesh.weld_.push_back(split.middle_);
                return id;
            };
            for (std::size_t i = 0; i < faces.size(); ++i) {
                const auto t = input.triangles_[i];
                const auto a = t.x, b = t.y, c = t.z;
                Children(
                    {a, b, c, midpoint(a, b), midpoint(b, c), midpoint(c, a)},
                    faces[i],
                    triangles,
                    next);
            }
            mesh.triangles_.swap(triangles);
            mesh.triangle_faces_.swap(next);
        }
        if (!result) {
            return {};
        }
        result->positions_.reserve(n + points.size());
        result->normals_.reserve(n + points.size());
        result->positions_.insert(
            result->positions_.end(), source.positions_.begin(), source.positions_.end());
        result->normals_.insert(
            result->normals_.end(), source.normals_.begin(), source.normals_.end());
        double error = 0.;
        for (std::size_t i = 0; i < points.size(); ++i) {
            result->positions_.emplace_back(points[i]);
            result->normals_.emplace_back(normals[i]);
            error = std::max(error, glm::distance(Point(result->positions_.back()), points[i]));
        }
        result->deviation_ = source.deviation_ + error;
    }
    Index              count = 0;
    std::vector<Index> remap(result->positions_.size(), kAbsent);
    for (auto& id : result->weld_) {
        if (remap[id] == kAbsent) {
            remap[id] = count++;
        }
        id = remap[id];
    }
    if (!Detail::AuditPackedShell(*result, count)) {
        return {};
    }
    return result;
}
}
