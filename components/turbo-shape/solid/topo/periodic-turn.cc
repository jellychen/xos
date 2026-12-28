/**
 * @file periodic-turn.cc
 * @brief Joins verified sectors into periodic supports with circular edges and paired seams.
 * @details Follows SMLib full-turn topology. See solid/NOTICE.
 */

#include "periodic-turn.h"

#include "body-data.h"
#include "patch-shell.h"
#include "solid/construct/revolve.h"

#include <algorithm>
#include <array>
#include <limits>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using Index          = std::uint32_t;
constexpr auto kNone = std::numeric_limits<Index>::max();

/**
 * @brief Counts equal sectors of a full meridian sweep.
 * @param surface First support in a band.
 * @return One for a deck, two or four for a wall, zero for an invalid basis.
 */
Index Sectors(const Surface& surface) {
    if (const auto* net = surface.ControlNet()) {
        const auto& u = net->basis_[0];
        if (u.Degree() != 2 || (u.Count() != 3 && u.Count() != 5)) {
            return 0;
        }
        return 8 / (u.Count() - 1);
    }
    return std::get_if<PlaneForm>(surface.Form()) ? 1 : 0;
}

/**
 * @brief Reassembles rational quarter spans in increasing U with each joint stored once.
 * @param sectors Consecutive supports of a single wall.
 * @param gap Maximum certified trim gap of the generating sweep.
 * @return Closed nine-column net or an invalid support on any discontinuity.
 */
Surface JoinWall(std::span<const Surface> sectors, double gap) {
    const auto& first = *sectors.front().ControlNet();
    const auto& v     = first.basis_[1];
    const auto  width = first.basis_[0].Count();
    /*
     * A simple internal knot cannot be reinterpreted as a Bezier junction.
     * Replacing its multiplicity would change the wall under identical poles.
     */
    const auto& angular = first.basis_[0];
    if (!angular.IsClamped() || (width == 5 && angular.Knots()[3] != angular.Knots()[4])) {
        return {};
    }
    const auto u = Basis::Create(2, std::array{0., 0., 0., 1., 1., 2., 2., 3., 3., 4., 4., 4.});
    if (!u) {
        return {};
    }
    Tensor net{
        {*u, v},
        {}
    };
    net.controls_.resize(9 * v.Count());
    /*
     * Independently placed sectors of an inclined turn need not round their
     * common ray identically. Preserve the first station and admit a joint
     * only when the homogeneous row has the same weights and was certified
     * within the sector builder's existing geometric bound.
     */
    const auto matches = [gap](glm::dvec4 a, glm::dvec4 b) {
        return a.w == b.w && a.w > 0. && glm::length(a - b) <= gap * a.w;
    };
    std::size_t offset = 0;
    for (const auto& support : sectors) {
        const auto* patch = support.ControlNet();
        if (!patch || patch->basis_ != first.basis_) {
            return {};
        }
        for (std::size_t j = 0; j < v.Count(); ++j) {
            const auto row = patch->controls_.begin() + j * width;
            const auto out = net.controls_.begin() + 9 * j + offset;
            if (offset && !matches(*out, *row)) {
                return {};
            }
            const auto skip = offset ? 1u : 0u;
            std::copy_n(row + skip, width - skip, out + skip);
        }
        offset += width - 1;
    }
    for (std::size_t i = 0; i < net.controls_.size(); i += 9) {
        if (!matches(net.controls_[i], net.controls_[i + 8])) {
            return {};
        }
        net.controls_[i + 8] = net.controls_[i];
    }
    return Surface::Nurbs(std::move(net));
}

/**
 * @brief Assembles the seam station of a complete turn using original vertex identities.
 */
class Station {
public:

    /**
     * @brief Prepares a source-vertex lookup and borrows the new records.
     * @param source Verified split shell.
     * @param shell Periodic output.
     * @param geometry Per-face supports and trim tables.
     */
    Station(const Boundary& source, Boundary& shell, TrimGeometry& geometry)
        : source_(source), shell_(shell), g_(geometry), vertex_(source.vertices_.size(), kNone) {
        g_.gap_         = source.geometry_->gap_;
        g_.uncertainty_ = source.geometry_->uncertainty_;
    }

    /**
     * @brief Marks the two cap loops adjacent to each circular wall pair.
     * @param pairs First indices of the selected pairs in the split boundary.
     * @return True for disjoint wall pairs with the required shared incidence.
     */
    bool Select(std::span<const Index> pairs) {
        copies_.resize(source_.edges_.size(), kNone);
        rings_.resize(source_.loops_.size(), kNone);
        Index next = 2;
        for (auto i : pairs) {
            if (i < next || i >= source_.faces_.size() || i + 1 >= source_.faces_.size()) {
                return false;
            }
            const auto& face  = source_.faces_[i];
            const auto& other = source_.faces_[i + 1];
            const auto& a     = source_.loops_[face.first_];
            const auto& b     = source_.loops_[other.first_];
            if (face.size_ != 1 || other.size_ != 1 || a.size_ != 4 || b.size_ != 4 ||
                source_.uses_[a.first_ + 1].twin_ != b.first_ + 3 ||
                source_.uses_[a.first_ + 3].twin_ != b.first_ + 1) {
                return false;
            }
            for (Index side : {0u, 2u}) {
                const auto& edge = source_.uses_[a.first_ + side];
                const auto& cap  = source_.uses_[edge.twin_];
                const auto& loop = source_.loops_[cap.loop_];
                if (loop.size_ != 2 || loop.face_ != side / 2 || rings_[cap.loop_] != kNone ||
                    source_.uses_[cap.next_].twin_ != b.first_ + side) {
                    return false;
                }
                rings_[cap.loop_] = side == 0 ? cap.next_ : edge.twin_;
            }
            next = i + 2;
        }
        return true;
    }

    /**
     * @brief Copies unaffected mixed-profile trims and collapses only the marked rings.
     * @param face Original cap or unchanged wall patch.
     * @return False if a directed interval is already paired.
     */
    bool Copy(const Face& face) {
        const auto id = Index(shell_.faces_.size());
        shell_.faces_.push_back({face.plane_, Index(shell_.loops_.size()), face.size_});
        const auto& original = *source_.geometry_;
        for (Index l = face.first_; l < face.first_ + face.size_; ++l) {
            const auto  first = Index(shell_.uses_.size());
            const auto& loop  = source_.loops_[l];
            if (rings_[l] != kNone) {
                const auto& u = source_.uses_[rings_[l]];
                const auto  v = Vertex(u.vertex_);
                shell_.loops_.push_back({id, first, 1});
                if (!Use(v, rim_[v], id == 1, first, 4, u.uv_)) {
                    return false;
                }
                continue;
            }
            shell_.loops_.push_back({id, first, loop.size_});
            for (Index j = 0; j < loop.size_; ++j) {
                const auto  h      = loop.first_ + j;
                const auto& u      = source_.uses_[h];
                auto&       vertex = vertex_[u.vertex_];
                if (vertex == kNone) {
                    vertex = Index(shell_.vertices_.size());
                    shell_.vertices_.push_back(source_.vertices_[u.vertex_]);
                    rim_.push_back(kNone);
                } else if (rim_[vertex] != kNone) {
                    return false;
                }
                auto& edge = copies_[u.edge_];
                if (edge == kNone) {
                    edge                 = Edge();
                    g_.curves_[edge]     = original.curves_[u.edge_];
                    g_.tolerances_[edge] = original.tolerances_[u.edge_];
                }
                if (!Use(
                        vertex,
                        edge,
                        source_.edges_[u.edge_].x == h,
                        first + (j + 1) % loop.size_,
                        4,
                        u.uv_)) {
                    return false;
                }
                g_.maps_.back()       = original.maps_[h];
                g_.sides_.back()      = original.sides_[h];
                g_.transverse_.back() = original.transverse_[h];
            }
        }
        return true;
    }

    /**
     * @brief Replaces each cap ring by one complete circle, including bore rings.
     * @param face Original horizontal face.
     * @return True for consistently oriented exterior and interior rings.
     */
    bool Deck(const Face& face) {
        const auto index = Index(shell_.faces_.size());
        shell_.faces_.push_back({face.plane_, Index(shell_.loops_.size()), face.size_});
        for (Index l = face.first_; l < face.first_ + face.size_; ++l) {
            const auto& loop = source_.loops_[l];
            if (loop.size_ != 2 && loop.size_ != 4) {
                return false;
            }
            const auto& use    = source_.uses_[loop.first_];
            const auto  vertex = Vertex(use.vertex_);
            const auto  first  = Index(shell_.uses_.size());
            shell_.loops_.push_back({index, first, 1});
            const bool positive = source_.edges_[use.edge_].x == loop.first_;
            if (!Use(vertex, rim_[vertex], positive, first, 4, use.uv_)) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Records one wall between two complete rim curves.
     * @param face First original sector.
     * @param reversed True when V decreases along the meridian.
     * @return True when the station and both neighboring rings are consistent.
     */
    bool Wall(const Face& face, bool reversed) {
        const auto& loop = source_.loops_[face.first_];
        if (face.size_ != 1 || loop.size_ != 4) {
            return false;
        }
        const auto& surface = g_.surfaces_.back();
        const auto& net     = *surface.ControlNet();
        const auto  first   = Index(shell_.uses_.size());
        const auto  a       = Vertex(source_.uses_[loop.first_].vertex_);
        const auto  b       = Vertex(source_.uses_[loop.first_ + 3].vertex_);
        if (a == b || rim_[a] == kNone || rim_[b] == kNone) {
            return false;
        }
        shell_.loops_.push_back({Index(shell_.faces_.size()), first, 4});
        shell_.faces_.push_back({{}, Index(shell_.loops_.size() - 1), 1});
        const Index seam = Edge();
        g_.curves_[seam] = surface.IsoCurveChecked(0, 0.);
        if (!g_.curves_[seam]) {
            return false;
        }
        for (const auto id : {a, b}) {
            const Index  side  = (id == a) == reversed ? 1 : 0;
            const double level = net.basis_[1].Range()[side];
            auto         curve = surface.IsoCurveChecked(1, level);
            if (!curve) {
                return false;
            }
            auto& ring = g_.curves_[rim_[id]];
            if (!ring) {
                ring = std::move(curve);
            } else {
                if (ring->Space() != curve->Space()) {
                    return false;
                }
                const auto points = curve->Controls();
                for (std::size_t k = 0; k < points.size(); ++k) {
                    const auto p = ring->Controls()[k], q = points[k];
                    if (p.w != q.w || !(glm::length(p - q) <= p.w * g_.tolerances_[rim_[id]])) {
                        return false;
                    }
                }
            }
        }
        return Use(a, rim_[a], true, first + 1, reversed ? 1 : 0, {}) &&
               Use(a, seam, !reversed, first + 2, 3, {}) &&
               Use(b, rim_[b], false, first + 3, reversed ? 0 : 1, {}) &&
               Use(b, seam, reversed, first, 2, {});
    }

    /**
     * @brief Checks reciprocal use ownership and exact endpoint incidence.
     * @return True when every ring and seam has both directed uses.
     */
    bool Complete() const {
        for (Index i = 0; i < shell_.edges_.size(); ++i) {
            const auto e = shell_.edges_[i];
            if (e.x == kNone || e.y == kNone) {
                return false;
            }
            const auto& a = shell_.uses_[e.x];
            const auto& b = shell_.uses_[e.y];
            if (a.vertex_ != shell_.uses_[b.next_].vertex_ ||
                b.vertex_ != shell_.uses_[a.next_].vertex_) {
                return false;
            }
            if (!g_.curves_[i]) {
                if (copies_.empty() || a.vertex_ == b.vertex_) {
                    return false;
                }
                continue;
            }
            const auto controls = g_.curves_[i]->Controls();
            for (bool end : {false, true}) {
                const auto  p      = end ? controls.back() : controls.front();
                const auto& vertex = shell_.vertices_[end ? b.vertex_ : a.vertex_];
                if (!(glm::distance(glm::dvec3(p) / p.w, vertex) <= g_.tolerances_[i])) {
                    return false;
                }
            }
        }
        return !shell_.faces_.empty();
    }

private:

    /**
     * @brief Allocates one undirected curve and its paired use slots.
     * @return New local edge id.
     */
    Index Edge() {
        const auto i = Index(shell_.edges_.size());
        shell_.edges_.emplace_back(kNone, kNone);
        g_.curves_.emplace_back();
        g_.tolerances_.push_back(std::max(3. * g_.gap_, 1.e-7));
        return i;
    }

    /**
     * @brief Creates one station vertex and one rim shared by neighboring faces.
     * @param old Original vertex on the initial ray.
     * @return Output vertex id.
     */
    Index Vertex(Index old) {
        auto& v = vertex_[old];
        if (v == kNone) {
            v = Index(shell_.vertices_.size());
            shell_.vertices_.push_back(source_.vertices_[old]);
            rim_.push_back(Edge());
        }
        return v;
    }

    /**
     * @brief Appends one oriented boundary use with its own parameter interval.
     * @param vertex Tail vertex.
     * @param edge Shared spatial curve.
     * @param positive True if the face traverses the curve in increasing parameter order.
     * @param next Successor in the same ring.
     * @param side Tensor side or four for a planar cap.
     * @param uv Initial planar parameter pair.
     * @return False for a repeated orientation.
     */
    bool
    Use(Index vertex, Index edge, bool positive, Index next, unsigned char side, glm::dvec2 uv) {
        const auto h    = Index(shell_.uses_.size());
        auto&      pair = shell_.edges_[edge];
        if (pair[!positive] != kNone) {
            return false;
        }
        pair[!positive] = h;
        const auto twin = pair[positive];
        if (twin != kNone) {
            shell_.uses_[twin].twin_ = h;
        }
        auto& map = g_.maps_.emplace_back();
        g_.sides_.push_back(side);
        auto& fixed = g_.transverse_.emplace_back(0.);
        if (side < 4) {
            const auto& net   = *g_.surfaces_.back().ControlNet();
            const auto  range = net.basis_[side < 2 ? 0 : 1].Range();
            map.nodes_        = {
                {range.x, range.x},
                {range.y, range.y}
            };
            uv    = SideUV(net, side, positive ? range.x : range.y);
            fixed = glm::dvec2(uv[side < 2 ? 1 : 0]);
        }
        shell_.uses_.push_back({vertex, edge, Index(shell_.loops_.size() - 1), next, twin, uv});
        return true;
    }

    /**
     * @brief Immutable source, output incidence, geometry and original station mapping.
     */
    const Boundary&    source_;
    Boundary&          shell_;
    TrimGeometry&      g_;
    std::vector<Index> vertex_, rim_, copies_, rings_;
};

/**
 * @brief Compares native plane placement without allowing changes of orientation.
 * @param a Record placement.
 * @param b Reconstructed placement.
 * @return True when all three vectors agree.
 */
bool SamePlane(const PlaneForm& a, const PlaneForm& b) {
    return a.origin_ == b.origin_ && a.du_ == b.du_ && a.dv_ == b.dv_;
}

/**
 * @brief Rejects changed trim maps or changed interior controls on a detached record.
 * @param a Untrusted geometry.
 * @param b Geometry derived from verified sectors.
 * @return True for exact reconstruction, including edge directions.
 */
bool SameGeometry(const TrimGeometry& a, const TrimGeometry& b) {
    if (a.ball_ || !a.bands_.empty() || a.reversed_ != b.reversed_ || a.sides_ != b.sides_ ||
        a.transverse_ != b.transverse_ || a.tolerances_ != b.tolerances_ || a.gap_ != b.gap_ ||
        a.uncertainty_ != b.uncertainty_ || a.maps_.size() != b.maps_.size() ||
        a.surfaces_.size() != b.surfaces_.size() || a.curves_.size() != b.curves_.size()) {
        return false;
    }
    for (Index i = 0; i < a.maps_.size(); ++i) {
        if (a.maps_[i].nodes_ != b.maps_[i].nodes_ || a.maps_[i].gap_ != b.maps_[i].gap_) {
            return false;
        }
    }
    for (Index i = 0; i < a.curves_.size(); ++i) {
        if (!b.curves_[i]) {
            if (a.curves_[i]) {
                return false;
            }
            continue;
        }
        if (!a.curves_[i] || a.curves_[i]->Space() != b.curves_[i]->Space() ||
            !std::ranges::equal(a.curves_[i]->Controls(), b.curves_[i]->Controls())) {
            return false;
        }
    }
    for (Index i = 0; i < a.surfaces_.size(); ++i) {
        const auto& s = a.surfaces_[i];
        const auto& t = b.surfaces_[i];
        if (!s) {
            return false;
        }
        if (const auto* q = t.ControlNet()) {
            const auto* p = s.ControlNet();
            if (!p || p->basis_ != q->basis_ || p->controls_ != q->controls_) {
                return false;
            }
            const auto* x = s.LinearSupport();
            const auto* y = t.LinearSupport();
            if (bool(x) != bool(y) ||
                (x && (x->kind_ != y->kind_ || x->radius_ != y->radius_ ||
                       x->end_radius_ != y->end_radius_ || x->height_ != y->height_ ||
                       x->origin_ != y->origin_ || x->x_ != y->x_ || x->z_ != y->z_))) {
                return false;
            }
        } else {
            const auto* plane = std::get_if<PlaneForm>(s.Form());
            if (!plane || !SamePlane(*plane, std::get<PlaneForm>(*t.Form()))) {
                return false;
            }
        }
    }
    return true;
}
}

/**
 * @brief Turns a closed chain of meridian curves about its axis.
 * @param profile Connected meridian in world coordinates.
 * @param axis Directed axis of revolution.
 * @return Closed periodic boundary or failure.
 */
Body PeriodicTurn::Create(std::span<const Curve> profile, const RotationAxis& axis) {
    return Join(Revolve(profile, axis));
}

/**
 * @brief Turns a polygon of radii and elevations through one revolution.
 * @param profile Closed meridian without a repeated endpoint.
 * @param base Starting frame.
 * @return Closed periodic boundary or failure.
 */
Body PeriodicTurn::Create(std::span<const glm::dvec2> profile, const PlaneForm& base) {
    return Join(Revolve(profile, 2. * std::numbers::pi, base));
}

/**
 * @brief Retains independent plane trims while sewing complete circular walls.
 * @param charts Validated extrusion patches.
 * @param pairs Ordered first faces of full circular pairs.
 * @return Periodic profile only if every joint and rim agrees.
 */
Body PeriodicTurn::JoinProfile(Body charts, std::span<const Index> pairs) {
    if (pairs.empty()) {
        return {};
    }
    return Join(std::move(charts), pairs);
}

/**
 * @brief Joins a verified cycle without inferring adjacency by position.
 * @param charts Complete regular sectors produced by the meridian or section builder.
 * @param pairs First faces of selected pairs, empty for a full revolution.
 * @return Periodic solid with face areas in the new ordering.
 */
Body PeriodicTurn::Join(Body charts, std::span<const Index> pairs) {
    if (!charts || !charts.data_->patch_mass_ || !charts.Shell().geometry_) {
        return {};
    }
    const auto& source   = charts.Shell();
    const auto& g        = *source.geometry_;
    const auto& original = *charts.data_->patch_mass_;
    auto        data     = std::make_shared<BodyData>();
    auto        geometry = std::make_shared<TrimGeometry>();
    auto        mass     = std::make_unique<PatchMass>();
    Station     station(source, data->shell_, *geometry);
    if (!pairs.empty() && (!g.bands_.empty() || g.turn_ || !station.Select(pairs))) {
        return {};
    }
    for (Index i = 0; i < source.faces_.size();) {
        const auto& support = g.surfaces_[i];
        const auto  n       = pairs.empty()                                       ? Sectors(support)
                              : std::binary_search(pairs.begin(), pairs.end(), i) ? 2u
                                                                                  : 1u;
        if (!pairs.empty() && n == 2 && (Sectors(support) != 2 || g.reversed_[i])) {
            return {};
        }
        if (!n || i + n > source.faces_.size()) {
            return {};
        }
        double area = 0.;
        for (Index j = i; j < i + n; ++j) {
            if (g.reversed_[j] != g.reversed_[i]) {
                return {};
            }
            area += original.areas_[j];
        }
        mass->areas_.push_back(area);
        geometry->reversed_.push_back(g.reversed_[i]);
        if (n == 1) {
            geometry->surfaces_.push_back(support);
            if (!(pairs.empty() ? station.Deck(source.faces_[i])
                                : station.Copy(source.faces_[i]))) {
                return {};
            }
        } else {
            auto wall = JoinWall(std::span(g.surfaces_).subspan(i, n), g.gap_);
            if (!wall) {
                return {};
            }
            wall.linear_ = support.linear_;
            geometry->surfaces_.push_back(std::move(wall));
            if (!station.Wall(source.faces_[i], g.reversed_[i])) {
                return {};
            }
        }
        i += n;
    }
    if (!station.Complete()) {
        return {};
    }
    mass->squares_    = original.squares_;
    mass->products_   = original.products_;
    data->patch_mass_ = std::move(mass);
    data->area_       = charts.Area();
    data->volume_     = charts.Volume();
    data->centroid_   = charts.Centroid();
    auto turn         = std::shared_ptr<PeriodicTurn>(new PeriodicTurn(std::move(charts), data));
    turn->pairs_.assign(pairs.begin(), pairs.end());
    geometry->turn_        = std::move(turn);
    data->shell_.geometry_ = std::move(geometry);
    if (!data->shell_.IsClosedManifold()) {
        return Body(BodyStatus::TOPOLOGY);
    }
    return Body(std::move(data));
}

/**
 * @brief Accounts for each removed half-wall before the input chart.
 * @param chart Face on the original split representation.
 * @return Mixed-profile face or no value for a different representation.
 */
std::optional<Index> PeriodicTurn::ProfileFace(Index chart) const noexcept {
    if (pairs_.empty() || chart >= charts_.Shell().faces_.size()) {
        return {};
    }
    return chart - Index(std::lower_bound(pairs_.begin(), pairs_.end(), chart) - pairs_.begin());
}

/**
 * @brief Reconstructs an independently owned native shell with the same ordering.
 * @return New periodic boundary.
 */
Body PeriodicTurn::Rebuild() const {
    return trims_.empty() ? Join(charts_, pairs_) : Chamfer(stock_.x, stock_.y, stock_.z, stock_.w);
}

/**
 * @brief Compares the complete incidence and supports, even after the original has expired.
 * @param shell Candidate record.
 * @return True only when every circular ring and parameter seam is unchanged.
 */
bool PeriodicTurn::Matches(const Boundary& shell) const {
    if (!shell.geometry_ || shell.geometry_->turn_.get() != this) {
        return false;
    }
    auto owner = owner_.lock();
    if (!owner) {
        owner = Rebuild().data_;
        if (!owner) {
            return false;
        }
    }
    const auto& ref = owner->shell_;
    if (&ref == &shell) {
        return true;
    }
    if (shell.vertices_ != ref.vertices_ || shell.edges_ != ref.edges_ ||
        shell.uses_.size() != ref.uses_.size() || shell.faces_.size() != ref.faces_.size() ||
        shell.loops_.size() != ref.loops_.size()) {
        return false;
    }
    for (Index i = 0; i < ref.uses_.size(); ++i) {
        const auto& a = shell.uses_[i];
        const auto& b = ref.uses_[i];
        if (a.vertex_ != b.vertex_ || a.loop_ != b.loop_ || a.edge_ != b.edge_ ||
            a.twin_ != b.twin_ || a.next_ != b.next_ || a.uv_ != b.uv_) {
            return false;
        }
    }
    for (Index i = 0; i < ref.loops_.size(); ++i) {
        const auto a = shell.loops_[i], b = ref.loops_[i];
        if (a.first_ != b.first_ || a.face_ != b.face_ || a.size_ != b.size_) {
            return false;
        }
    }
    for (Index i = 0; i < ref.faces_.size(); ++i) {
        const auto& a = shell.faces_[i];
        const auto& b = ref.faces_[i];
        if (a.first_ != b.first_ || a.size_ != b.size_ || !SamePlane(a.plane_, b.plane_)) {
            return false;
        }
    }
    return shell.geometry_ == ref.geometry_ || SameGeometry(*shell.geometry_, *ref.geometry_);
}

/**
 * @brief Restores native labels and continuous U coordinates across display sectors.
 * @param tolerance Maximum deviation in model units.
 * @param origin Floating render origin.
 * @return Packed mesh with welded sector boundaries and duplicated UV seams.
 */
RenderMesh PeriodicTurn::Mesh(double tolerance, const glm::dvec3& origin) const {
    if (!trims_.empty()) {
        const auto data = owner_.lock();
        return data ? RimMesh(data->shell_, tolerance, origin) : RenderMesh{};
    }
    auto mesh = charts_.Triangulate(tolerance, origin);
    if (!mesh) {
        return mesh;
    }
    const auto&             surfaces = charts_.Shell().geometry_->surfaces_;
    std::vector<glm::uvec3> ranges(surfaces.size());
    for (Index i = 0, f = 0; i < surfaces.size(); ++f) {
        const Index n = pairs_.empty()                                        ? Sectors(surfaces[i])
                        : std::binary_search(pairs_.begin(), pairs_.end(), i) ? 2u
                                                                              : 1u;
        for (Index j = 0; j < n; ++j) {
            ranges[i + j] = {f, j, n};
        }
        i += n;
    }
    std::vector<unsigned char> visited(mesh.uvs_.size());
    for (std::size_t i = 0; i < mesh.triangles_.size(); ++i) {
        auto&      label = mesh.triangle_faces_[i];
        const auto span  = ranges[label];
        label            = span.x;
        if (span.z == 1) {
            continue;
        }
        const auto tri = mesh.triangles_[i];
        for (auto v : {tri.x, tri.y, tri.z}) {
            if (!visited[v]) {
                auto& u    = mesh.uvs_[v].x;
                u          = (float(span.y) + u) / float(span.z);
                visited[v] = 1;
            }
        }
    }
    return mesh;
}
}
