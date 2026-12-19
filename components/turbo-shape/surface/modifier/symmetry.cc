/**
 * @file symmetry.cc
 * @brief Reflects an oriented halfedge complex with shared seam edges and exact corner lineage.
 */

#include "symmetry.h"

#include "surface/algorithms/intersections.h"
#include "surface/algorithms/normals.h"
#include "surface/algorithms/subdivision-charts.h"
#include "surface/algorithms/texture-layers.h"
#include "surface/doctor/doctor.h"
#include "surface/doctor/inspect-index.h"
#include "surface/scoped-recycler.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <utility>

namespace XOS::TS::Surface {

namespace {

/**
 * @brief Applies a plane translation to one copied point without narrowing intermediate offsets.
 * @param point Source position or rest coordinate.
 * @param normal Unit normal in model space.
 * @param distance Signed displacement along the unit normal.
 * @return True when the result fits the configured surface scalar.
 */
bool Translate(Point& point, const glm::dvec3& normal, double distance) {
    for (int i = 0; i < 3; ++i) {
        const double value = std::fma(distance, normal[i], double(point[i]));
        if (!(std::abs(value) <= std::numeric_limits<Scalar>::max())) {
            return false;
        }
        point[i] = Scalar(value);
    }
    return true;
}

/**
 * @brief Reuses only boundary samples at the plane, retaining original vertex handles.
 * @param source Inspected input.
 * @param child Private working version.
 * @param normal Unit plane normal.
 * @param options Plane origin and absolute weld tolerance.
 * @param map Original slots to shared or newly allocated vertices.
 * @return False on mixed sides, overflow, interior welds or a fully coplanar mesh.
 */
bool MirrorVertices(
    const Mesh&       source,
    Mesh&             child,
    const glm::dvec3& normal,
    const Symmetry&   options,
    SymmetryMap&      map) {
    const auto distance = [&](const Point& p) {
        return glm::dot(normal, glm::dvec3(p[0], p[1], p[2])) - options.offset_;
    };
    auto rest = child.GetVertexProperty<Point>("v:sculpt:base");
    int  side = 0;
    for (auto v : source.Vertices()) {
        Point        p    = source.GetPosition(v);
        const double d    = distance(p);
        const bool   weld = std::abs(d) <= options.weld_distance_;
        if (weld) {
            if (!source.IsBoundary(v) || !Translate(p, normal, -d)) {
                return false;
            }
            if (d != 0) {
                child.SetPosition(v, p);
            }
            map.vertices_[v.Index()] = v;
        } else {
            const int sign = d > 0 ? 1 : -1;
            if ((side && side != sign) || !Translate(p, normal, -2 * d)) {
                return false;
            }
            side            = sign;
            const auto copy = child.AddVertex(p);
            child.CopyVertexCustomProperties(v, copy);
            map.vertices_[v.Index()] = copy;
        }
        if (rest) {
            Point base = rest[v];
            if (!Translate(base, normal, (weld ? -1 : -2) * distance(base))) {
                return false;
            }
            rest.Set(map.vertices_[v.Index()], base);
        }
    }
    return side != 0;
}

/**
 * @brief Allocates one reversed pair per non-seam edge and records remaining boundary sides.
 * @param source Unmodified control connectivity.
 * @param child Candidate with all mirrored positions.
 * @param closed Whether every boundary edge must be consumed by the seam.
 * @param map Endpoint correspondence and reversed side outputs.
 * @param rim Remaining unpaired sides on the two halves.
 * @return False for an interior seam or an unpaired solid edge.
 */
bool MirrorEdges(
    const Mesh&            source,
    Mesh&                  child,
    bool                   closed,
    SymmetryMap&           map,
    std::vector<Halfedge>& rim) {
    for (auto edge : source.Edges()) {
        const auto h = source.GetHalfedge(edge, 0), twin = source.OppositeHalfedge(h);
        const auto a = source.FromVertex(h), b = source.ToVertex(h);
        const auto u = map.vertices_[a.Index()], v = map.vertices_[b.Index()];
        if (a == u && b == v) {
            if (!source.IsBoundary(edge)) {
                return false;
            }
            map.reversed_[h.Index()]    = twin;
            map.reversed_[twin.Index()] = h;
            continue;
        }
        const auto copy             = child.NewEdge(v, u);
        map.reversed_[h.Index()]    = copy;
        map.reversed_[twin.Index()] = child.OppositeHalfedge(copy);
        child.CopyEdgeCustomProperties(edge, child.GetEdge(copy));
        if (source.IsBoundary(edge)) {
            if (closed) {
                return false;
            }
            const auto empty = source.IsBoundary(h) ? h : twin;
            rim.push_back(empty);
            rim.push_back(map.reversed_[empty.Index()]);
        }
    }
    return true;
}

/**
 * @brief Rebuilds each reflected polygon in reverse order using the original face degree.
 * @param source Immutable original mesh.
 * @param child Candidate with both sets of directed edges.
 * @param map Original side correspondences, updated with face lineage.
 */
void MirrorFaces(const Mesh& source, Mesh& child, SymmetryMap& map) {
    for (auto f : source.Faces()) {
        const auto copy = child.NewFace();
        child.CopyFaceCustomProperties(f, copy);
        map.faces_[f.Index()] = copy;

        /*
         * A reversed edge ends at its former origin. Its texture and corner tags
         * therefore belong to the previous side, even on a shared seam edge.
         */
        for (auto h : source.Halfedges(f)) {
            const auto previous  = source.PrevHalfedge(h);
            const auto reflected = map.reversed_[h.Index()];
            child.SetFace(reflected, copy);
            child.SetNextHalfedge(reflected, map.reversed_[previous.Index()]);
            child.CopyHalfedgeCustomProperties(previous, reflected);
        }
        child.SetHalfedge(copy, map.Corner(source, source.GetHalfedge(f)));
    }
    for (auto v : source.Vertices()) {
        const auto reflected = map.vertices_[v.Index()];
        if (reflected != v) {
            const auto h = source.GetHalfedge(v);
            child.SetHalfedge(reflected, child.OppositeHalfedge(map.reversed_[h.Index()]));
        }
    }
}

/**
 * @brief Links open chains across the seam without merging independent boundary fans.
 * @param child Candidate whose interior cycles are complete.
 * @param rim Unoccupied sides of the source and its copy.
 * @return False if any vertex has zero or multiple successors along the boundary.
 */
bool LinkRim(Mesh& child, const std::vector<Halfedge>& rim) {
    if (rim.empty()) {
        return true;
    }
    std::vector<Halfedge> outgoing(child.VerticesSize());
    for (auto h : rim) {
        const auto v    = child.FromVertex(h);
        auto&      slot = outgoing[v.Index()];
        if (slot.IsValid()) {
            return false;
        }
        slot = h;
        child.SetHalfedge(v, h);
    }
    for (auto h : rim) {
        const auto next = outgoing[child.ToVertex(h).Index()];
        if (!next.IsValid()) {
            return false;
        }
        child.SetNextHalfedge(h, next);
    }
    return true;
}

/**
 * @brief Reflects an authored UV layer, splitting vertex-only coordinates at the welded seam.
 * @param source Original chart owner.
 * @param child Complete candidate receiving the new chart.
 * @param map Original to mirrored elements.
 * @param options Selected texture axes.
 * @param name Vertex property name with its domain prefix.
 */
template <class T>
void FlipChart(
    const Mesh&        source,
    Mesh&              child,
    const SymmetryMap& map,
    const Symmetry&    options,
    const std::string& name) {
    auto cornerName    = name;
    cornerName.front() = 'h';
    auto vertices      = child.GetVertexProperty<T>(name);
    auto corners       = child.GetHalfedgeProperty<T>(cornerName);
    if (!vertices && !corners) {
        return;
    }
    const auto flip = [&](T sample) {
        if (options.flip_u_) {
            sample[0] = 1 - sample[0];
        }
        if (options.flip_v_) {
            sample[1] = 1 - sample[1];
        }
        return sample;
    };

    /*
     * A welded point has one position and may have two distinct texture samples.
     * Promote a vertex field only if both sides would disagree at that point.
     */
    bool promote = false;
    if (vertices) {
        for (auto v : source.Vertices()) {
            const auto copy  = map.vertices_[v.Index()];
            const auto value = flip(vertices[v]);
            if (v != copy) {
                vertices.Set(copy, value);
            } else if (value[0] != vertices[v][0] || value[1] != vertices[v][1]) {
                promote = true;
            }
        }
    }
    if (!corners) {
        if (!promote) {
            return;
        }
        corners = child.AddHalfedgeProperty<T>(cornerName, T(0));
        for (auto h : source.Halfedges()) {
            if (!source.IsBoundary(h)) {
                corners.Set(h, vertices[source.ToVertex(h)]);
            }
        }
    }
    for (auto h : source.Halfedges()) {
        if (!source.IsBoundary(h)) {
            corners.Set(map.Corner(source, h), flip(corners[h]));
        }
    }
}

/**
 * @brief Reflects each recognized UV layer once, including corner-only charts.
 * @param source Control version.
 * @param child Assembled output.
 * @param map Mirrored handles.
 * @param options Selected texture axes.
 */
void FlipCharts(const Mesh& source, Mesh& child, const SymmetryMap& map, const Symmetry& options) {
    Detail::EachTextureLayer(source, [&](const std::string& name, auto sample) {
        FlipChart<decltype(sample)>(source, child, map, options, name);
    });
}

}

/**
 * @brief Creates a private mirrored copy and audits every surface before publication.
 * @param source Read-only control mesh.
 * @param mapping Optional handle correspondence, replaced only after verification.
 * @return Accepted independent version or null for invalid geometry or parameters.
 */
std::shared_ptr<Mesh> Symmetry::Preview(const Mesh& source, SymmetryMap* mapping) const {
    return IsManifoldWithoutIntersections(source) ? PreviewChecked(source, mapping) : nullptr;
}

/**
 * @brief Reflects an inspected mesh and checks the entire joined surface.
 * @param source Original or preceding mirror stage with a verified contact pass.
 * @param mapping Optional correspondence, published only on success.
 * @param index Optional retained inspection of the generated mirror stage.
 * @return Accepted independent version or null.
 */
std::shared_ptr<Mesh> Symmetry::PreviewChecked(
    const Mesh&           source,
    SymmetryMap*          mapping,
    Detail::ContactIndex* index) const {
    /*
     * Normalize a bounded direction. An unscaled norm can overflow or round to
     * a subnormal that turns the intended reflection into a non-rigid transform.
     */
    const double scale = std::max({std::abs(normal_.x), std::abs(normal_.y), std::abs(normal_.z)});
    if (!(scale > 0) || !std::isfinite(scale)) {
        return {};
    }
    const glm::dvec3 direction(normal_.x / scale, normal_.y / scale, normal_.z / scale);
    const double     length = glm::length(direction);
    constexpr size_t kLimit = std::min<uintmax_t>(kMaxIndex, SIZE_MAX) - 1;
    if (!(length > 0) || !std::isfinite(length) || !std::isfinite(offset_) ||
        !(weld_distance_ >= 0) || !std::isfinite(weld_distance_) || !source.FacesCount() ||
        source.VerticesSize() > kLimit / 2 || source.HalfedgesSize() > kLimit / 2 ||
        source.FacesSize() > kLimit / 2 || !Detail::SubdivisionCharts(source).Valid(source) ||
        (source.HasVertexProperty("v:normal") && !source.GetVertexProperty<Normal>("v:normal")) ||
        (source.HasFaceProperty("f:normal") && !source.GetFaceProperty<Normal>("f:normal")) ||
        (source.HasVertexProperty("v:sculpt:base") &&
         !source.GetVertexProperty<Point>("v:sculpt:base"))) {
        return {};
    }

    const Detail::ScopedRecycler scope;
    auto                         child = source.MakeSnapshot();
    child->reserve(
        source.VerticesSize() + source.VerticesCount(),
        source.EdgesSize() + source.EdgesCount(),
        source.FacesSize() + source.FacesCount());
    SymmetryMap map;
    map.vertices_.resize(source.VerticesSize());
    map.reversed_.resize(source.HalfedgesSize());
    map.faces_.resize(source.FacesSize());
    std::vector<Halfedge> rim;
    if (!MirrorVertices(source, *child, direction / length, *this, map) ||
        !MirrorEdges(source, *child, require_closed_, map, rim)) {
        return {};
    }
    MirrorFaces(source, *child, map);
    if (!LinkRim(*child, rim)) {
        return {};
    }

    /*
     * Even when open patches are allowed, an actual closed output must pass the
     * full solid audit. Never publish a doubled disk, pinch or inward shell.
     */
    const auto audit = Doctor::Detail::InspectWithIndex(*child, {}, index);
    if (!audit.IsCleanSurface() || audit.open_halfedges_.size() != rim.size()) {
        return {};
    }
    if (flip_u_ || flip_v_) {
        FlipCharts(source, *child, map, *this);
    }
    if (!RefreshNormalCaches(*child)) {
        return {};
    }
    if (mapping) {
        *mapping = std::move(map);
    }
    if (index) {
        index->source_ = child->MakeSnapshot();
    }
    return child;
}

/**
 * @brief Commits the entire reflected mesh after topology and geometry checks.
 * @param mesh Active control cage.
 * @param mapping Optional accepted correspondences.
 * @return True after replacing the active version.
 */
bool Symmetry::Apply(Mesh& mesh, SymmetryMap* mapping) const {
    SymmetryMap map;
    const auto  child = Preview(mesh, mapping ? &map : nullptr);
    if (!child) {
        return false;
    }
    mesh = *child;
    if (mapping) {
        *mapping = std::move(map);
    }
    return true;
}

/**
 * @brief Replaces only the isolated modifier stage on success.
 * @param work Private version supplied by the stack.
 * @return True after complete validation of the reflected stage.
 */
bool Symmetry::operator()(std::shared_ptr<Mesh>& work) const {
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
