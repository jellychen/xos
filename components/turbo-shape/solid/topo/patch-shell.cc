/**
 * @file patch-shell.cc
 * @brief Assembles planar and tensor faces around shared spatial curves and exact native trims.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "patch-shell.h"

#include "ball-form.h"
#include "incidence.h"
#include "periodic-turn.h"
#include "wall-trim.h"
#include "solid/nurbs/basis-rows.h"
#include "solid/surface/projector.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using Point                     = glm::dvec3;
constexpr double kBoundaryLimit = .001;

/**
 * @brief Checks clamping, interior continuity and positive projective weights.
 * @param net Tensor surface in native parameters.
 * @return True if its four isoparametric sides are recoverable.
 */
bool Clamped(const Tensor& net) noexcept {
    for (const auto& space : net.basis_) {
        if (!space.IsClamped() || space.Count() > 4096 || !space.Degree() ||
            !Detail::MatchingEndSpans(space)) {
            return false;
        }
        const auto knots = space.Knots();
        for (auto i = space.Degree() + 1; i < space.Count(); ++i) {
            if (knots[i] == knots[i - space.Degree()]) {
                return false;
            }
        }
    }
    return std::all_of(
        net.controls_.begin(), net.controls_.end(), [](const auto& p) { return p.w > 0.; });
}

/**
 * @brief Adds the exact support and oriented vertex cycles of a face.
 * @param shell Incidence under construction.
 * @param geometry Independent curve and surface tables.
 * @param edges Endpoint lookup shared by all faces.
 * @param input Oriented trims on the candidate support.
 * @return Construction diagnostic.
 */
BodyStatus Attach(
    Boundary&           shell,
    TrimGeometry&       geometry,
    Detail::ShellEdges& edges,
    const TrimmedFace&  input) {
    const auto* form = input.surface_.Form();
    if (!form || input.holes_.size() > 64 ||
        !(std::isfinite(input.uncertainty_) && input.uncertainty_ >= 0.)) {
        return BodyStatus::INVALID_PROFILE;
    }
    geometry.uncertainty_ = std::max(geometry.uncertainty_, input.uncertainty_);
    PlaneForm plane{{}, {}, {}};
    if (const auto* p = std::get_if<PlaneForm>(form)) {
        plane             = *p;
        const auto normal = glm::normalize(glm::cross(plane.du_, plane.dv_));
        plane.du_         = glm::normalize(plane.du_);
        plane.dv_         = glm::cross(normal, plane.du_);
        geometry.surfaces_.push_back(Surface::Plane(plane));
        geometry.reversed_.push_back(input.reversed_);

        /*
         * Keep native UVs on the original support. Only the working frame
         * used for outward integration and planar filling needs to flip.
         */
        if (input.reversed_) {
            plane.dv_ = -plane.dv_;
        }
        if (!geometry.surfaces_.back()) {
            return BodyStatus::INVALID_FRAME;
        }
    } else if (const auto* wall = std::get_if<AxialForm>(form)) {
        if (wall->kind_ != AxialKind::LINEAR || !(wall->end_radius_ > 0.) ||
            input.outer_.size() < 4 || !input.holes_.empty()) {
            return BodyStatus::INVALID_PROFILE;
        }
        geometry.surfaces_.push_back(input.surface_);
        geometry.reversed_.push_back(input.reversed_);
    } else {
        const auto* net = std::get_if<Tensor>(form);
        if (!net || !Clamped(*net) || !input.holes_.empty() || input.outer_.size() < 3) {
            return BodyStatus::INVALID_PROFILE;
        }
        geometry.surfaces_.push_back(input.surface_);
        geometry.reversed_.push_back(input.reversed_);
    }
    shell.faces_.push_back(
        {plane, unsigned(shell.loops_.size()), unsigned(input.holes_.size() + 1)});
    std::size_t corners = 0;
    for (std::size_t i = 0; i <= input.holes_.size(); ++i) {
        const auto& ring = i ? input.holes_[i - 1] : input.outer_;
        if (ring.size() < 2 || ring.size() > 4096 - corners ||
            shell.uses_.size() + ring.size() > (1u << 21)) {
            return BodyStatus::LIMIT;
        }
        for (const auto id : ring) {
            if (id >= shell.vertices_.size()) {
                return BodyStatus::TOPOLOGY;
            }
        }
        std::span<const std::uint32_t> ids;
        if (!input.edge_ids_.empty()) {
            if (corners + ring.size() > input.edge_ids_.size()) {
                return BodyStatus::TOPOLOGY;
            }
            ids = std::span(input.edge_ids_).subspan(corners, ring.size());
        }
        if (!Detail::AddLoop(shell, ring, {}, edges, ids)) {
            return BodyStatus::TOPOLOGY;
        }
        corners += ring.size();
    }
    if (!input.edge_ids_.empty() && corners != input.edge_ids_.size()) {
        return BodyStatus::TOPOLOGY;
    }
    return BodyStatus::SUCCESS;
}

/**
 * @brief Orients each edge by its own increasing curve parameter and checks both ends.
 * @param shell Complete topology.
 * @param geometry Empty curve slots to populate.
 * @param edges Endpoint lookup.
 * @param curves Optional curve definitions keyed by identity or vertex pair.
 * @param resolution Allowed endpoint roundoff.
 * @return True when every supplied curve is consumed exactly once.
 */
bool BindEdges(
    Boundary&                  shell,
    TrimGeometry&              geometry,
    const Detail::ShellEdges&  edges,
    std::span<const CurveEdge> curves,
    double                     resolution) {
    geometry.curves_.resize(edges.size());
    geometry.tolerances_.resize(edges.size(), 1e-7);
    geometry.maps_.resize(shell.uses_.size());
    geometry.sides_.resize(shell.uses_.size(), 4);
    geometry.transverse_.resize(shell.uses_.size());
    for (const auto& item : curves) {
        const auto [a, b] = std::pair{item.vertices_.x, item.vertices_.y};
        const auto it     = edges.find(Detail::EdgeKey(a, b, item.id_));
        if (it == edges.end() || geometry.curves_[it->second] || !item.curve_.Space().IsClamped() ||
            item.curve_.Controls().size() > 4096) {
            return false;
        }
        auto& pair = shell.edges_[it->second];
        if (shell.uses_[pair.x].vertex_ != a) {
            std::swap(pair.x, pair.y);
        }
        if (shell.uses_[pair.x].vertex_ != a || shell.uses_[pair.y].vertex_ != b) {
            return false;
        }
        geometry.curves_[it->second] = item.curve_;
    }

    for (unsigned i = 0; i < shell.faces_.size(); ++i) {
        if (std::get_if<Tensor>(geometry.surfaces_[i].Form()) &&
            !Detail::PrepareBand(shell, geometry, i, resolution)) {
            return false;
        }
    }
    for (unsigned id = 0; id < shell.edges_.size(); ++id) {
        const auto& curve = geometry.curves_[id];
        if (!curve) {
            continue;
        }
        const auto pair = shell.edges_[id];
        const auto r    = curve->Space().Range();
        for (unsigned i = 0; i < 2; ++i) {
            const auto p      = curve->Point(r[i]);
            const auto vertex = shell.uses_[pair[i]].vertex_;
            if (!p) {
                return false;
            }
            const auto gap = glm::length(*p - shell.vertices_[vertex]);
            if (gap <= resolution) {
                continue;
            }

            // A plane ending on a fitted fillet may use the intersection
            // vertex of the adjacent rail instead of its ideal circle point.
            if (curve->Space().Degree() != 2 || !Detail::BandCorner(shell, pair, vertex, gap)) {
                return false;
            }
            geometry.tolerances_[id] = std::max(geometry.tolerances_[id], 3. * gap);
            geometry.gap_            = std::max(geometry.gap_, gap);
        }
    }
    for (const auto e : shell.edges_) {
        const auto a      = shell.vertices_[shell.uses_[e.x].vertex_],
                   b      = shell.vertices_[shell.uses_[e.y].vertex_];
        const auto length = glm::length(a - b);
        if (!(length > resolution && std::isfinite(length))) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Tests collapse of a complete native boundary to a single pole.
 * @param curve Extracted boundary spline.
 * @param resolution Geometric rounding allowance.
 * @return True if every Cartesian control coincides with the first.
 */
bool Collapsed(const Curve& curve, double resolution) noexcept {
    const auto first = curve.Controls().front();
    for (const auto p : curve.Controls()) {
        if (!(p.w > 0. && glm::length(Point(p) / p.w - Point(first) / first.w) <= resolution)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Recovers a constant coordinate from the edge middle when a pole has many preimages.
 * @details The projected endpoint at the pole takes the first parameter in grid order.
 * The far side instead uses the middle's constant coordinate if its whole curve fits.
 * @param surface Native tensor support.
 * @param curve Spatial edge at a collapsed corner.
 * @param side Natural side number.
 * @param map Certified boundary correspondence.
 * @param uv Native coordinate initially on the natural side.
 */
void FitPole(
    const Surface&      surface,
    const Curve&        curve,
    unsigned            side,
    const ParameterMap& map,
    glm::dvec2&         uv) {
    if (map.nodes_.size() != 2 || map.gap_ <= 1e-7) {
        return;
    }
    const auto axis = side < 2 ? 1u : 0u;
    const auto r    = curve.Space().Range();
    const auto a = curve.Point(r.x), b = curve.Point(r.y), m = curve.Point(.5 * (r.x + r.y));
    if (!a || !b || !m) {
        return;
    }
    const auto             tol = 1.5 * map.gap_;
    const SurfaceProjector projector(surface);
    const auto             from = projector.Project(*a, tol), to = projector.Project(*b, tol);
    if (!from || !to || ((*from)[axis] == uv[axis] && (*to)[axis] == uv[axis])) {
        return;
    }
    const auto mid = projector.Project(*m, tol);
    if (!mid || (*mid)[axis] == uv[axis]) {
        return;
    }
    const auto iso = surface.IsoCurveChecked(axis, (*mid)[axis]);
    if (!iso || iso->Space().Degree() != curve.Space().Degree() ||
        iso->Controls().size() != curve.Controls().size()) {
        return;
    }
    const bool reverse  = map.nodes_.front().y > map.nodes_.back().y;
    const auto controls = iso->Controls();
    const auto ratio =
        curve.Controls().front().w / (reverse ? controls.back() : controls.front()).w;
    const auto natural = surface.IsoCurveChecked(axis, uv[axis]);
    if (!natural || !std::ranges::equal(natural->Space().Knots(), iso->Space().Knots())) {
        return;
    }
    for (std::size_t i = 0; i < controls.size(); ++i) {
        const auto j = reverse ? controls.size() - 1 - i : i;
        const auto p = curve.Controls()[i], q = controls[j], n = natural->Controls()[j];
        if (!(std::abs(p.w - ratio * q.w) <= 8e-15 * p.w &&
              glm::length(Point(p) / p.w - Point(q) / q.w) <= tol &&
              glm::length(Point(n) / n.w - Point(q) / q.w) <= map.gap_)) {
            return;
        }
    }
    uv[axis] = (*mid)[axis];
}

/**
 * @brief Associates each oriented use with one interval on a side of the tensor domain.
 * @param shell Closed oriented incidence.
 * @param g Candidate trim tables.
 * @param face Face index.
 * @param net Exact support control net.
 * @param resolution Geometric rounding threshold for collapsed sides.
 * @return True when each noncollapsed side is covered once in the required orientation.
 */
bool BindPatch(
    Boundary&     shell,
    TrimGeometry& g,
    unsigned      face,
    const Tensor& net,
    double        resolution) {
    const auto&                         loop = shell.loops_[shell.faces_[face].first_];
    std::array<std::optional<Curve>, 4> sides;
    unsigned                            missing = 0;
    for (unsigned s = 0; s < 4; ++s) {
        const auto axis = s < 2 ? 1u : 0u;
        sides[s]        = g.surfaces_[face].IsoCurveChecked(axis, net.basis_[axis].Range()[s % 2]);
        if (!sides[s]) {
            return false;
        }
        if (Collapsed(*sides[s], resolution)) {
            sides[s].reset();
            ++missing;
        }
    }
    if (loop.size_ + missing > 4 && missing <= 1) {
        return Detail::BindPartition(shell, g, face, sides, resolution);
    }
    if (loop.size_ + missing != 4) {
        return false;
    }
    for (unsigned j = 0; j < loop.size_; ++j) {
        const auto           index = loop.first_ + j;
        auto&                u     = shell.uses_[index];
        const auto           edge  = shell.edges_[u.edge_];
        std::optional<Curve> segment;
        const auto&          explicitCurve = g.curves_[u.edge_];
        if (!explicitCurve) {
            segment = Curve::LineChecked(
                shell.vertices_[shell.uses_[edge.x].vertex_],
                shell.vertices_[shell.uses_[edge.y].vertex_]);
            if (!segment) {
                return false;
            }
        }
        const auto& curve = explicitCurve ? *explicitCurve : *segment;
        double      best  = kBoundaryLimit;
        for (unsigned s = 0; s < 4; ++s) {
            if (!sides[s]) {
                continue;
            }
            const bool positive = (s == 0 || s == 3) != bool(g.reversed_[face]);
            const bool reversed = positive != (index == edge.x);
            auto       match    = MatchBoundary(curve, *sides[s], reversed, best);
            if (match && (match.gap_ < best || !g.maps_[index])) {
                best            = match.gap_;
                g.sides_[index] = static_cast<unsigned char>(s);
                g.maps_[index]  = std::move(match);
            }
        }
        if (!g.maps_[index]) {
            return false;
        }
        sides[g.sides_[index]].reset();
        const auto  side = g.sides_[index];
        const auto& map  = g.maps_[index];
        u.uv_ =
            Detail::SideUV(net, side, index == edge.x ? map.nodes_.front().y : map.nodes_.back().y);
        if (missing) {
            FitPole(g.surfaces_[face], curve, side, map, u.uv_);
        }
        g.transverse_[index] = glm::dvec2(u.uv_[side < 2 ? 1 : 0]);
        const auto uv        = shell.TrimPoint(index, 0.);
        if (!uv) {
            return false;
        }
        u.uv_                  = *uv;
        g.gap_                 = std::max(g.gap_, best);
        g.tolerances_[u.edge_] = std::max(g.tolerances_[u.edge_], 3. * best);
    }
    return true;
}

/**
 * @brief Checks a planar trim over its whole control hull and reconstructs corner coordinates.
 * @param shell Candidate incidence.
 * @param geometry Spatial curves shared with neighboring supports.
 * @param face Face index.
 * @param resolution Planarity threshold.
 * @return True only for fully coplanar edge geometry.
 */
bool BindPlane(Boundary& shell, const TrimGeometry& geometry, unsigned face, double resolution) {
    const auto& f      = shell.faces_[face];
    const auto& plane  = std::get<PlaneForm>(*geometry.surfaces_[face].Form());
    const auto  normal = glm::cross(plane.du_, plane.dv_);
    for (auto l = f.first_; l < f.first_ + f.size_; ++l) {
        const auto& loop = shell.loops_[l];

        /*
         * Two distinct arcs may bound a planar region. A doubled straight chord
         * has zero area and cannot be used as a cap.
         */
        if (loop.size_ == 2 && !geometry.curves_[shell.uses_[loop.first_].edge_] &&
            !geometry.curves_[shell.uses_[loop.first_ + 1].edge_]) {
            return false;
        }
        for (unsigned j = 0; j < loop.size_; ++j) {
            const auto index = loop.first_ + j;
            auto&      u     = shell.uses_[index];
            const auto delta = shell.vertices_[u.vertex_] - plane.origin_;
            if (!(std::abs(glm::dot(delta, normal)) <= resolution)) {
                return false;
            }
            if (const auto& curve = geometry.curves_[u.edge_]) {
                for (const auto p : curve->Controls()) {
                    if (!(p.w > 0. && std::abs(glm::dot(Point(p) / p.w - plane.origin_, normal)) <=
                                          resolution)) {
                        return false;
                    }
                }
            }
            u.uv_ = {glm::dot(delta, plane.du_), glm::dot(delta, plane.dv_)};
        }
    }
    return true;
}
}

/**
 * @brief Assembles a curved B-rep without converting its boundaries to polygons.
 * @param vertices Shared positions in model units.
 * @param faces Outward face loops and supports.
 * @param curves Increasing spatial edge definitions.
 * @return Verified independent snapshot or a failure diagnostic.
 */
Body Body::FromPatches(
    std::span<const Point>       vertices,
    std::span<const TrimmedFace> faces,
    std::span<const CurveEdge>   curves) {
    if (vertices.size() < 4 || faces.size() < 4 || vertices.size() > (1u << 20) ||
        faces.size() > (1u << 19) || curves.size() > (1u << 20)) {
        return Body(BodyStatus::INVALID_PROFILE);
    }
    auto lo = vertices.front(), hi = lo;
    for (const auto& p : vertices) {
        if (!std::isfinite(glm::length(p))) {
            return Body(BodyStatus::INVALID_PROFILE);
        }
        lo = glm::min(lo, p);
        hi = glm::max(hi, p);
    }
    const double size = glm::length(hi - lo);
    if (!(size > 1e-35 && size < 1e35)) {
        return Body(BodyStatus::PRECISION);
    }
    const auto resolution = std::max(
        size * 1e-11,
        64. * std::numeric_limits<double>::epsilon() * std::max(glm::length(lo), glm::length(hi)));
    auto  data      = std::make_shared<Detail::BodyData>();
    auto& shell     = data->shell_;
    auto  geometry  = std::make_shared<TrimGeometry>();
    shell.geometry_ = geometry;
    shell.vertices_.assign(vertices.begin(), vertices.end());
    shell.faces_.reserve(faces.size());
    shell.loops_.reserve(faces.size());
    geometry->surfaces_.reserve(faces.size());
    geometry->reversed_.reserve(faces.size());
    Detail::ShellEdges edges;
    edges.reserve(2 * faces.size());
    for (const auto& input : faces) {
        const auto status = Attach(shell, *geometry, edges, input);
        if (status != BodyStatus::SUCCESS) {
            return Body(status);
        }
    }
    if (!shell.IsClosedManifold() || !BindEdges(shell, *geometry, edges, curves, resolution)) {
        return Body(BodyStatus::TOPOLOGY);
    }
    for (unsigned i = 0; i < faces.size(); ++i) {
        if (geometry->Band(i)) {
            continue;
        }
        const auto* form  = geometry->surfaces_[i].Form();
        const auto* net   = std::get_if<Tensor>(form);
        const bool  valid = net ? BindPatch(shell, *geometry, i, *net, resolution)
                            : std::get_if<AxialForm>(form)
                                ? Detail::BindWall(shell, *geometry, i, resolution)
                                : BindPlane(shell, *geometry, i, resolution);
        if (!valid) {
            return Body(BodyStatus::INVALID_PROFILE);
        }
    }
    if (!Detail::JoinExteriorTrim(shell, *geometry) || !Detail::ValidatePatches(shell)) {
        return Body(BodyStatus::INTERSECTION);
    }
    if (!Detail::MeasurePatches(*data)) {
        return Body(BodyStatus::PRECISION);
    }
    return Body(std::move(data));
}

namespace {
/**
 * @brief Replays the exact loops, supports and increasing edge curves into a new candidate.
 * @param shell Complete incidence and geometry tables.
 * @param face Optional replacement index.
 * @param surface Replacement support when the index exists.
 * @param surfaces Optional batch of support replacements.
 * @param curves Optional batch of edge replacements.
 * @return Reconstructed body or failure.
 */
Body Rebuild(
    const Boundary&                 shell,
    std::size_t                     face,
    const Surface&                  surface,
    std::span<const Surface* const> surfaces = {},
    std::span<const Curve* const>   curves   = {}) {
    const auto&              geometry = shell.geometry_;
    std::vector<TrimmedFace> faces(shell.faces_.size());
    for (unsigned i = 0; i < faces.size(); ++i) {
        auto& f            = faces[i];
        f.surface_         = !surfaces.empty() && surfaces[i]
                                 ? *surfaces[i]
                                 : (face == i ? surface : geometry->surfaces_[i]);
        f.uncertainty_     = geometry->uncertainty_;
        f.reversed_        = geometry->reversed_[i];
        const auto& source = shell.faces_[i];
        f.edge_ids_.reserve(shell.loops_[source.first_].size_);
        for (unsigned k = 0; k < source.size_; ++k) {
            const auto& loop = shell.loops_[source.first_ + k];
            auto&       ring = k ? f.holes_.emplace_back() : f.outer_;
            ring.reserve(loop.size_);
            for (unsigned j = 0; j < loop.size_; ++j) {
                const auto& use = shell.uses_[loop.first_ + j];
                ring.push_back(use.vertex_);
                f.edge_ids_.push_back(use.edge_ + 1);
            }
        }
    }
    std::vector<CurveEdge> edges;
    for (unsigned i = 0; i < shell.edges_.size(); ++i) {
        const auto& saved = geometry->curves_[i];
        if (const auto* c =
                !curves.empty() && curves[i] ? curves[i] : (saved ? &*saved : nullptr)) {
            const auto p = shell.edges_[i];
            edges.push_back({
                {shell.uses_[p.x].vertex_, shell.uses_[p.y].vertex_},
                *c, i + 1
            });
        }
    }
    return Body::FromPatches(shell.vertices_, faces, edges);
}
}

/**
 * @brief Replays a joint surface and edge edit using the original incidence and orientations.
 * @param shell Original checked boundary.
 * @param surfaces New supports by face or null to retain the originals.
 * @param curves New oriented curves by edge or null to retain the originals.
 * @return Snapshot after full patch and shell validation.
 */
Body Detail::ReplayPatches(
    const Boundary&                 shell,
    std::span<const Surface* const> surfaces,
    std::span<const Curve* const>   curves) {
    if (!shell.geometry_ || surfaces.size() != shell.faces_.size() ||
        curves.size() != shell.edges_.size()) {
        return {};
    }
    return Rebuild(shell, shell.faces_.size(), {}, surfaces, curves);
}

/**
 * @brief Checks a mutable copy's derived tables against a fresh body reconstruction.
 * @param shell Complete boundary whose topology and table sizes have been checked.
 * @param result Optional destination for the verified reconstruction.
 * @return True when stored corner coordinates and monotone maps are reproducible.
 */
bool Detail::RecheckPatches(const Boundary& shell, Body* result) {
    if (shell.geometry_ && shell.geometry_->turn_) {
        if (!shell.geometry_->turn_->Matches(shell)) {
            return false;
        }
        if (result) {
            auto candidate = shell.geometry_->turn_->Rebuild();
            if (!candidate) {
                return false;
            }
            *result = std::move(candidate);
        }
        return true;
    }
    if (shell.geometry_ && shell.geometry_->ball_) {
        const auto& ball = *shell.geometry_->ball_;
        if (!ball.Closed(shell)) {
            return false;
        }
        if (result) {
            auto candidate = Ball(ball.center_, ball.radius_, ball.place_);
            if (!candidate) {
                return false;
            }
            *result = std::move(candidate);
        }
        return true;
    }
    auto rebuilt = Rebuild(shell, shell.faces_.size(), {});
    if (!rebuilt) {
        return false;
    }
    const auto& ref = rebuilt.Shell();
    const auto& a   = *shell.geometry_;
    const auto& b   = *ref.geometry_;
    if (shell.edges_ != ref.edges_ || a.reversed_ != b.reversed_ || a.sides_ != b.sides_ ||
        a.transverse_ != b.transverse_ || a.tolerances_ != b.tolerances_ || a.gap_ != b.gap_) {
        return false;
    }
    /*
     * Planar fill uses the outward frame, while trim queries use the native
     * frame. Neither may drift independently on an edited boundary copy.
     */
    for (unsigned i = 0; i < shell.faces_.size(); ++i) {
        const auto* first  = a.Band(i);
        const auto* second = b.Band(i);
        if (bool(first) != bool(second) || (first && !first->Matches(*second))) {
            return false;
        }
        if (const auto* plane = std::get_if<PlaneForm>(a.surfaces_[i].Form())) {
            const auto& outward = shell.faces_[i].plane_;
            if (outward.origin_ != plane->origin_ || outward.du_ != plane->du_ ||
                outward.dv_ != (a.reversed_[i] ? -plane->dv_ : plane->dv_)) {
                return false;
            }
        }
    }
    for (unsigned i = 0; i < shell.uses_.size(); ++i) {
        const auto x = shell.uses_[i].uv_, y = ref.uses_[i].uv_;
        if (!(glm::length(x - y) <= 1e-12 * (1. + glm::length(y))) ||
            a.maps_[i].nodes_ != b.maps_[i].nodes_ || a.maps_[i].gap_ != b.maps_[i].gap_) {
            return false;
        }
    }
    if (result) {
        *result = std::move(rebuilt);
    }
    return true;
}

/**
 * @brief Rebuilds from the original rings and shared edges with one replacement support.
 * @param face Index of an existing spline face.
 * @param surface Replacement tensor surface.
 * @return Independent verified edit. Failure never mutates the original snapshot.
 */
Body Body::WithSurface(std::size_t face, const Surface& surface) const {
    const auto& shell    = Shell();
    const auto& geometry = shell.geometry_;
    if (!geometry || geometry->ball_ || geometry->turn_ || face >= shell.faces_.size() ||
        !std::get_if<Tensor>(surface.Form()) ||
        !std::get_if<Tensor>(geometry->surfaces_[face].Form())) {
        return Body(BodyStatus::INVALID_PROFILE);
    }
    return Rebuild(shell, face, surface);
}

}
