/**
 * @file mesh-array.cc
 * @brief Builds rigid arrays in an isolated mesh while preserving the control handles.
 */

#include "mesh-array.h"

#include "array-seams.h"
#include "array-translation.h"
#include "base/parallel/parallel.h"
#include "surface/algorithms/normals.h"
#include "surface/algorithms/subdivision-charts.h"
#include "surface/algorithms/texture-layers.h"
#include "surface/doctor/doctor.h"
#include "surface/scoped-recycler.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <span>
#include <string>
#include <type_traits>
#include <utility>

#include <glm/ext/matrix_transform.hpp>

namespace XOS::TS::Surface {

namespace {

/**
 * @brief Rejects a transform with a nonfinite coefficient before any mesh setter can sanitize it.
 * @param p Translation, direction or model position.
 * @return True for finite coordinates.
 */
bool Finite(glm::dvec3 p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

/**
 * @brief Widens a point without converting a double mesh through single precision.
 * @param p Position in the current mesh scalar.
 * @return Position used for transform and range arithmetic.
 */
glm::dvec3 Wide(const Point& p) {
    return {p[0], p[1], p[2]};
}

/**
 * @brief Checks the model scalar range before narrowing a transformed point.
 * @param p Displaced model or rest position.
 * @return True if all three components are representable.
 */
bool Fits(glm::dvec3 p) {
    constexpr auto kMax = std::numeric_limits<Scalar>::max();
    return std::abs(p.x) <= kMax && std::abs(p.y) <= kMax && std::abs(p.z) <= kMax;
}

/**
 * @brief Combines absolute and size-relative steps, guarding all subsequent slot arithmetic.
 * @param mesh Original control mesh.
 * @param options Requested array.
 * @param step Receives the final translation per member.
 * @param axis Receives the unit rotation axis.
 * @return False for invalid transforms or an output exceeding its slot or face budget.
 */
bool Prepare(const Mesh& mesh, const MeshArray& options, glm::dvec3& step, glm::dvec3& axis) {
    constexpr size_t kLimit = std::min<uintmax_t>(kMaxIndex, SIZE_MAX) - 1;
    const auto       n      = options.count_;
    if (!n || !mesh.FacesCount() || !mesh.VerticesSize() || n > kLimit / mesh.VerticesSize() ||
        !mesh.HalfedgesSize() || n > kLimit / mesh.HalfedgesSize() ||
        n > kLimit / mesh.FacesSize() ||
        (options.max_faces_ && n > options.max_faces_ / mesh.FacesCount()) ||
        (options.merge_ends_ && !options.merge_) || !(options.merge_distance_ >= 0) ||
        !std::isfinite(options.merge_distance_) || !std::isfinite(options.angle_) ||
        !Finite(options.axis_) || !Finite(options.center_) || !Finite(options.offset_) ||
        !Finite(options.relative_offset_) || !std::isfinite(options.uv_offset_.x) ||
        !std::isfinite(options.uv_offset_.y)) {
        return false;
    }

    /*
     * Normalize after scaling to avoid overflow or loss of tiny axis directions.
     */
    const auto   a     = glm::abs(options.axis_);
    const double scale = std::max({a.x, a.y, a.z});
    if (options.angle_ != 0 && !(scale > 0)) {
        return false;
    }
    axis = options.angle_ == 0 ? glm::dvec3(0, 0, 1) : glm::normalize(options.axis_ / scale);
    step = options.offset_;
    if (options.relative_offset_ != glm::dvec3(0)) {
        XOS::TS::Detail::Bounds bounds;
        for (auto v : mesh.Vertices()) {
            bounds.Extend(Wide(mesh.GetPosition(v)));
        }
        step += options.relative_offset_ * (bounds.high_ - bounds.low_);
    }
    return Finite(step) && (n == 1 || step != glm::dvec3(0) || options.angle_ != 0);
}

/**
 * @brief Applies one absolute transform and resolves all welds before creating any new edges.
 * @param source Verified control cage.
 * @param mesh Unpublished result.
 * @param options User parameters.
 * @param member Current nonzero copy index.
 * @param step Translation per member.
 * @param axis Unit rotation axis.
 * @param rim Weldable control vertices.
 * @param seams Retained boundary search buffers.
 * @param positions Reusable transformed control positions.
 * @param copy Destination handles for this member.
 * @return False for nonfinite points, ambiguous targets or invalid rest coordinates.
 */
bool Place(
    const Mesh&             source,
    Mesh&                   mesh,
    const MeshArray&        options,
    size_t                  member,
    glm::dvec3              step,
    glm::dvec3              axis,
    std::span<const Vertex> rim,
    Detail::ArraySeams&     seams,
    std::vector<Point>&     positions,
    ArrayCopy&              copy) {
    const auto   shift = double(member) * step;
    const double angle = double(member) * options.angle_;
    if (!Finite(shift) || !std::isfinite(angle)) {
        return false;
    }
    const auto rotation =
        angle == 0 ? glm::dmat3(1) : glm::dmat3(glm::rotate(glm::dmat4(1), angle, axis));
    const auto transform = [&](const Point& p) {
        auto value = Wide(p);
        if (angle != 0) {
            value = rotation * (value - options.center_) + options.center_;
        }
        return value + shift;
    };

    /*
     * Keep the shared input read-only. Workers own distinct point slots and
     * never write into the mesh's COW property pages.
     */
    Base::ParallelFor(positions.size(), 2048, [&](size_t i) {
        const Vertex v(i);
        if (source.Available(v)) {
            const auto p = transform(source.GetPosition(v));
            positions[i] =
                Fits(p) ? Point(p.x, p.y, p.z) : Point(std::numeric_limits<Scalar>::quiet_NaN());
        }
    });
    for (auto v : source.Vertices()) {
        if (!Finite(Wide(positions[v.Index()]))) {
            return false;
        }
    }

    copy.vertices_.assign(source.VerticesSize(), Vertex{});
    const bool close = options.merge_ends_ && member + 1 == options.count_;
    if (!rim.empty() && !seams.Match(mesh, rim, positions, options.merge_distance_, close, copy)) {
        return false;
    }
    auto rest = mesh.GetVertexProperty<Point>("v:sculpt:base");
    for (auto v : source.Vertices()) {
        auto& target = copy.vertices_[v.Index()];
        if (target.IsValid()) {
            continue;
        }
        target = mesh.AddVertex(positions[v.Index()]);
        mesh.CopyVertexCustomProperties(v, target);
        if (rest) {
            const auto p = transform(rest[v]);
            if (!Fits(p)) {
                return false;
            }
            rest.Set(target, Point(p.x, p.y, p.z));
        }
    }
    return true;
}

/**
 * @brief Copies edge pairs and polygon rings without a vertex-fan search per corner.
 * @param source Immutable control version.
 * @param mesh Private version with transformed positions.
 * @param first Index of the first new vertex in this member.
 * @param positions Unsnapped positions used to reject edge reversal.
 * @param copy Output correspondence for directed edges and faces.
 * @return False when welding collapses or inverts an edge.
 */
bool Connect(
    const Mesh&            source,
    Mesh&                  mesh,
    size_t                 first,
    std::span<const Point> positions,
    ArrayCopy&             copy) {
    copy.halfedges_.resize(source.HalfedgesSize());
    copy.faces_.resize(source.FacesSize());
    for (auto edge : source.Edges()) {
        auto h = source.GetHalfedge(edge, 0);
        if (source.IsBoundary(h)) {
            h = source.OppositeHalfedge(h);
        }
        const auto twin = source.OppositeHalfedge(h);
        const auto a = source.FromVertex(h), b = source.ToVertex(h);
        const auto u = copy.vertices_[a.Index()], v = copy.vertices_[b.Index()];
        Halfedge   target;
        if (u.Index() < first || v.Index() < first) {
            const auto original = Wide(positions[b.Index()]) - Wide(positions[a.Index()]);
            const auto moved    = Wide(mesh.GetPosition(v)) - Wide(mesh.GetPosition(u));
            if (!(glm::dot(original, moved) > 0)) {
                return false;
            }

            /*
             * Before the new member receives vertex representatives each old
             * boundary vertex has exactly one available outgoing halfedge.
             */
            if (source.IsBoundary(twin) && u.Index() < first && v.Index() < first) {
                const auto open = mesh.GetHalfedge(u);
                if (open.IsValid() && mesh.IsBoundary(open) && mesh.ToVertex(open) == v) {
                    target = open;
                }
            }
        }
        if (!target.IsValid()) {
            target = mesh.NewEdge(u, v);
            mesh.CopyEdgeCustomProperties(edge, mesh.GetEdge(target));
            mesh.CopyHalfedgeCustomProperties(twin, mesh.OppositeHalfedge(target));
        }
        mesh.CopyHalfedgeCustomProperties(h, target);
        copy.halfedges_[h.Index()]    = target;
        copy.halfedges_[twin.Index()] = mesh.OppositeHalfedge(target);
    }

    /*
     * Only the occupied side may write its face and corner. At a weld the
     * opposite side still carries the UV and material of the earlier member.
     */
    for (auto f : source.Faces()) {
        const auto target      = mesh.NewFace();
        copy.faces_[f.Index()] = target;
        mesh.CopyFaceCustomProperties(f, target);
        mesh.SetHalfedge(target, copy.halfedges_[source.GetHalfedge(f).Index()]);
        for (auto h : source.Halfedges(f)) {
            const auto side = copy.halfedges_[h.Index()];
            mesh.SetFace(side, target);
            mesh.SetNextHalfedge(side, copy.halfedges_[source.NextHalfedge(h).Index()]);
        }
    }
    for (auto v : source.Vertices()) {
        const auto target = copy.vertices_[v.Index()];
        const auto side   = copy.halfedges_[source.GetHalfedge(v).Index()];
        if (target.Index() >= first || mesh.IsBoundary(side)) {
            mesh.SetHalfedge(target, side);
        }
    }
    return true;
}

/**
 * @brief Reconstructs all surviving boundary loops after the final member.
 * @param mesh Candidate with intact interior rings and valid outgoing representatives.
 * @param closed Reject any unused side for a solid.
 * @return False when a rim has a missing or nonunique successor.
 */
bool LinkOpenSides(Mesh& mesh, bool closed) {
    for (auto h : mesh.Halfedges()) {
        if (!mesh.IsBoundary(h)) {
            continue;
        }
        const auto next = mesh.GetHalfedge(mesh.ToVertex(h));
        if (closed || mesh.GetHalfedge(mesh.FromVertex(h)) != h || !next.IsValid() ||
            !mesh.IsBoundary(next)) {
            return false;
        }
        mesh.SetNextHalfedge(h, next);
    }
    return true;
}

/**
 * @brief Translates only the new member's texture samples, including shared seam corners.
 * @param source Original domain and authored property names.
 * @param mesh Complete working member.
 * @param first First newly allocated vertex handle.
 * @param copy Incoming corner correspondence.
 * @param shift Absolute texture offset of this member.
 * @return False on a texture value outside its storage range.
 */
bool ShiftCharts(
    const Mesh&      source,
    Mesh&            mesh,
    size_t           first,
    const ArrayCopy& copy,
    glm::dvec2       shift) {
    if (shift == glm::dvec2(0)) {
        return true;
    }
    bool valid = true;
    Detail::EachTextureLayer(source, [&](std::string name, auto sample) {
        using T         = decltype(sample);
        const auto move = [&](auto& field, auto handle) {
            T value = field[handle];
            for (int i = 0; i < 2; ++i) {
                const auto component = double(value[i]) + shift[i];
                using Value          = std::remove_cvref_t<decltype(value[i])>;
                if (!(std::abs(component) <= std::numeric_limits<Value>::max())) {
                    valid = false;
                    return;
                }
                value[i] = Value(component);
            }
            field.Set(handle, value);
        };
        if (auto vertices = mesh.GetVertexProperty<T>(name)) {
            for (size_t i = first; i < mesh.VerticesSize(); ++i) {
                move(vertices, Vertex(i));
            }
        }
        name.front() = 'h';
        if (auto corners = mesh.GetHalfedgeProperty<T>(name)) {
            for (auto h : source.Halfedges()) {
                if (!source.IsBoundary(h)) {
                    move(corners, copy.halfedges_[h.Index()]);
                }
            }
        }
    });
    return valid;
}

/**
 * @brief Records the original member without assigning partners to tombstones.
 * @param source Verified control surface.
 * @param copy First map entry.
 */
void Identity(const Mesh& source, ArrayCopy& copy) {
    copy.vertices_.resize(source.VerticesSize());
    copy.halfedges_.resize(source.HalfedgesSize());
    copy.faces_.resize(source.FacesSize());
    for (auto v : source.Vertices()) {
        copy.vertices_[v.Index()] = v;
    }
    for (auto h : source.Halfedges()) {
        copy.halfedges_[h.Index()] = h;
    }
    for (auto f : source.Faces()) {
        copy.faces_[f.Index()] = f;
    }
}

}

/**
 * @brief Computes one angular interval for a complete circular pattern.
 * @param count Total members.
 * @param center Point on the axis.
 * @param axis Model-space rotation direction.
 * @return Array parameters with the angular step in radians.
 */
MeshArray MeshArray::Radial(size_t count, glm::dvec3 center, glm::dvec3 axis) noexcept {
    return {
        .count_  = count,
        .center_ = center,
        .axis_   = axis,
        .angle_  = count ? 2 * std::numbers::pi / double(count) : 0};
}

/**
 * @brief Builds members in order and validates the complete surface, including non-neighbors.
 * @param source Borrowed original mesh.
 * @param mapping Optional lineage published only with a valid result.
 * @return Private preview or null on refusal.
 */
std::shared_ptr<Mesh> MeshArray::Preview(const Mesh& source, ArrayMap* mapping) const {
    glm::dvec3 step, axis;
    if (!Prepare(source, *this, step, axis) || !Detail::SubdivisionCharts(source).Valid(source) ||
        (source.HasVertexProperty("v:normal") && !source.GetVertexProperty<Normal>("v:normal")) ||
        (source.HasFaceProperty("f:normal") && !source.GetFaceProperty<Normal>("f:normal")) ||
        (source.HasVertexProperty("v:sculpt:base") &&
         !source.GetVertexProperty<Point>("v:sculpt:base"))) {
        return {};
    }
    std::vector<Vertex> rim;
    {
        const auto audit = Doctor::Inspect(source);
        if (!audit.IsCleanSurface() ||
            (require_closed_ && !audit.watertight_ && (!merge_ || count_ == 1))) {
            return {};
        }
        if (merge_ && count_ > 1) {
            rim.reserve(audit.open_halfedges_.size());
            for (auto h : audit.open_halfedges_) {
                rim.push_back(source.FromVertex(h));
            }
        }
    }

    /*
     * Keep all source handles stable, including gaps left by deleted elements.
     * Without a requested map, storage is bounded by one member and its rim.
     */
    const Detail::ScopedRecycler scope;
    auto                         mesh = source.MakeSnapshot();
    ArrayMap                     map;
    if (mapping) {
        map.resize(count_);
        Identity(source, map.front());
    }
    if (count_ > 1) {
        mesh->reserve(
            source.VerticesSize() + (count_ - 1) * source.VerticesCount(),
            source.EdgesSize() + (count_ - 1) * source.EdgesCount(),
            source.FacesSize() + (count_ - 1) * source.FacesCount());
        if (!rim.empty()) {
            Detail::EachTextureLayer(source, [&](const std::string& name, auto sample) {
                Detail::CornerChart<decltype(sample)>(*mesh, name);
            });
        }

        ArrayCopy                scratch;
        Detail::ArraySeams       seams;
        Detail::ArrayTranslation translation(source, *this, step);
        std::vector<Point>       positions(source.VerticesSize());
        for (size_t i = 1; i < count_; ++i) {
            const auto first     = mesh->VerticesSize();
            const auto firstSide = mesh->HalfedgesSize();
            auto&      copy      = mapping ? map[i] : scratch;
            if (!Place(source, *mesh, *this, i, step, axis, rim, seams, positions, copy) ||
                !Connect(source, *mesh, first, positions, copy) ||
                !ShiftCharts(source, *mesh, first, copy, double(i) * uv_offset_)) {
                return {};
            }
            translation.Append(*mesh, copy, first, firstSide);
            if (!rim.empty()) {
                seams.Advance(rim, copy);
            }
        }

        /*
         * Links and contacts must also be checked between nonadjacent members.
         * Closed output always undergoes cavity orientation and volume checks.
         */
        if (!LinkOpenSides(*mesh, require_closed_)) {
            return {};
        }
        if (!translation.Verified(*mesh) && !Doctor::Inspect(*mesh).IsCleanSurface()) {
            return {};
        }
        if (!RefreshNormalCaches(*mesh)) {
            return {};
        }
    }
    if (mapping) {
        *mapping = std::move(map);
    }
    return mesh;
}

/**
 * @brief Commits the result and optional map transactionally.
 * @param mesh Current control version.
 * @param mapping Optional handle correspondence.
 * @return True after successful publication.
 */
bool MeshArray::Apply(Mesh& mesh, ArrayMap* mapping) const {
    ArrayMap map;
    auto     result = Preview(mesh, mapping ? &map : nullptr);
    if (!result) {
        return false;
    }
    mesh = *result;
    if (mapping) {
        *mapping = std::move(map);
    }
    return true;
}

/**
 * @brief Evaluates an isolated modifier stage.
 * @param work Candidate mesh.
 * @return True if the new array was accepted.
 */
bool MeshArray::operator()(std::shared_ptr<Mesh>& work) const {
    if (!work) {
        return false;
    }
    auto result = Preview(*work);
    if (!result) {
        return false;
    }
    work = std::move(result);
    return true;
}

}
