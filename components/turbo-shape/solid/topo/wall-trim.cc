/**
 * @file wall-trim.cc
 * @brief Certifies spatial bounds and selects a seam outside the entire trimmed wall.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "wall-trim.h"
#include "solid/query/roll-chart.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

namespace {
using Point            = glm::dvec3;
constexpr double kTurn = 2. * std::numbers::pi;

/**
 * @brief Computes a signed longitude relative to the supplied zero ray.
 * @param wall Analytic placement.
 * @param point Spatial point off the axis.
 * @return Principal angle in radians.
 */
double Angle(const AxialForm& wall, const Point& point) noexcept {
    const auto d = point - wall.origin_;
    return std::atan2(glm::dot(d, glm::cross(wall.z_, wall.x_)), glm::dot(d, wall.x_));
}

/**
 * @brief Moves the periodic cut into the gap between the two rails.
 * @param wall Frame initially aligned with the start of the lower arc.
 * @param rails Spatial curves at its two ends.
 * @param end Other end of the lower arc.
 * @param resolution Positional allowance.
 * @return True when the two projected control sectors are disjoint on the circle.
 */
bool ChooseSeam(
    AxialForm&                         wall,
    const std::array<const Curve*, 2>& rails,
    const Point&                       end,
    double                             resolution) noexcept {
    const auto                sweep = Angle(wall, end);
    const auto                right = sweep < 0. ? sweep + kTurn : sweep;
    std::array<glm::dvec2, 2> bands{glm::dvec2(0.), glm::dvec2(right)};
    for (unsigned i = 0; i < 2; ++i) {
        const auto base = i ? right : 0.;
        for (const auto p : rails[i]->Controls()) {
            if (!(p.w > 0.)) {
                return false;
            }
            const auto offset = std::remainder(Angle(wall, Point(p) / p.w) - base, kTurn);
            if (!(std::abs(offset) < .5 * std::numbers::pi)) {
                return false;
            }
            bands[i].x = std::min(bands[i].x, base + offset);
            bands[i].y = std::max(bands[i].y, base + offset);
        }
    }

    /*
     * Each control sector spans less than a half-turn. Positive rational
     * weights keep its entire rail inside the sector, including bulges
     * between knots. Neither rail can visit the chosen cut or the other rail.
     */
    const auto gap       = bands[0].x + kTurn - bands[1].y;
    const auto clearance = std::min(gap, bands[1].x - bands[0].y);
    if (!(clearance * std::min(wall.radius_, wall.end_radius_) > 8. * resolution)) {
        return false;
    }
    const auto seam = bands[0].x - .5 * gap;
    wall.x_         = std::cos(seam) * wall.x_ + std::sin(seam) * glm::cross(wall.z_, wall.x_);
    return true;
}

/**
 * @brief Certifies the radial defect over a complete positive-weight Bezier span.
 * @param span Polynomial or rational segment in native parameter order.
 * @param wall Rephased support.
 * @param side Rim or rail index.
 * @param forward Whether increasing curve parameter follows increasing wall coordinate.
 * @param resolution Axial rounding allowance on the rims.
 * @param limit Maximum radial deviation allowed on this edge.
 * @param gap Running bound on the spatial distance to the support.
 * @return True for one continuous monotone interval that avoids the cut.
 */
bool CheckSpan(
    const Curve&     span,
    const AxialForm& wall,
    unsigned         side,
    bool             forward,
    double           resolution,
    double&          gap,
    double           limit = .001) noexcept {
    const bool profile = side >= kProfileBase;
    const bool angular = side < 2 || side == kProfileBase || side == kProfileArc;
    const auto row     = span.Controls();
    const auto degree  = span.Space().Degree();
    if (!degree || degree > 16 || row.size() != degree + 1) {
        return false;
    }
    const auto             slope = (wall.end_radius_ - wall.radius_) / wall.height_;
    std::array<Point, 17>  cone;
    std::array<double, 17> choose;
    double                 previous = 0., first = 0., heightError = 0.;
    for (unsigned i = 0; i <= degree; ++i) {
        const auto p = row[i];
        if (!(p.w > 0.)) {
            return false;
        }
        const auto spatial = Point(p) / p.w;
        const auto d       = spatial - wall.origin_;
        const auto z       = glm::dot(wall.z_, d);
        const auto uv      = WallUV(wall, spatial, side);
        const auto along   = angular ? uv.x : z;
        if (profile && (std::abs(z - uv.y) > resolution ||
                        (side == kProfileBase && std::abs(z) > resolution) ||
                        (side == kProfileArc && z <= resolution))) {
            return false;
        }
        if (side < 2) {
            heightError = std::max(heightError, std::abs(z - uv.y));
        }
        if (!i) {
            first = along;
        } else if (profile && angular) {
            if ((forward ? along - previous : previous - along) < -resolution / wall.radius_) {
                return false;
            }
        } else if (!(forward ? along > previous : along < previous)) {
            return false;
        }
        previous     = along;
        const auto r = std::lerp(wall.radius_, wall.end_radius_, uv.y / wall.height_);
        cone[i]   = p.w * Point{glm::dot(d, wall.x_), glm::dot(d, glm::cross(wall.z_, wall.x_)), r};
        choose[i] = i ? choose[i - 1] * (degree + 1 - i) / i : 1.;
    }
    if ((profile && angular && (forward ? previous - first : first - previous) <= 0.) ||
        heightError > resolution || (angular && !(std::abs(previous - first) < .5 * kTurn))) {
        return false;
    }

    /*
     * The Bernstein coefficients of X² + Y² - R² divided by W² bound
     * the implicit residual. Divide by a lower bound for rho + R to
     * obtain a distance without conditioning the test on a sample count.
     */
    const auto radius   = std::min(wall.radius_, wall.end_radius_);
    double     residual = 0.;
    for (unsigned k = 0; k <= 2 * degree; ++k) {
        double value = 0., weight = 0.;
        for (unsigned i = k > degree ? k - degree : 0; i <= std::min(k, degree); ++i) {
            const auto j = k - i;
            const auto a = cone[i], b = cone[j];
            const auto factor = choose[i] * choose[j];
            value += factor * (a.x * b.x + a.y * b.y - a.z * b.z);
            weight += factor * row[i].w * row[j].w;
        }
        if (!(weight > 0. && std::isfinite(value) && std::isfinite(weight))) {
            return false;
        }
        residual = std::max(residual, std::abs(value) / weight);
    }
    const auto divisor =
        profile ? radius + std::sqrt(std::max(0., radius * radius - residual)) : radius;
    const auto error = residual / divisor + heightError + resolution * (1. + std::abs(slope));
    if (!(error < std::min(limit, .01 * radius))) {
        return false;
    }
    gap = std::max(gap, error);
    return true;
}

/**
 * @brief Subdivides a loose implicit bound, retaining the native spatial edge.
 * @param span One positive-weight Bezier piece.
 * @param wall Rephased profile cylinder.
 * @param role Position within the unrolled contour.
 * @param forward Direction relative to the checked coordinate.
 * @param resolution Numerical clearance.
 * @param gap Largest certified defect.
 * @param limit Certified allowance for the opposite rail.
 * @param depth Remaining bisections on each branch.
 * @return True if every subinterval satisfies the profile constraints.
 */
bool ProfileSpan(
    const Curve&     span,
    const AxialForm& wall,
    unsigned         role,
    bool             forward,
    double           resolution,
    double&          gap,
    unsigned         depth,
    double           limit) {
    if (CheckSpan(span, wall, role, forward, resolution, gap, limit)) {
        return true;
    }
    if (!depth || role != kProfileArc) {
        return false;
    }
    const auto r     = span.Space().Range();
    const auto parts = span.Split(std::midpoint(r.x, r.y));
    return parts &&
           ProfileSpan(parts->first, wall, role, forward, resolution, gap, depth - 1, limit) &&
           ProfileSpan(parts->second, wall, role, forward, resolution, gap, depth - 1, limit);
}

/**
 * @brief Certifies one flat base and an angularly ordered opposite chain with vertical steps.
 * @param shell Candidate with complete edge curves.
 * @param g Candidate chart and per-use attributes.
 * @param face Profiled cylinder index.
 * @param resolution Positional roundoff limit.
 * @return True for an injective chart with no repeated interval or axial backtracking.
 */
bool BindProfile(Boundary& shell, TrimGeometry& g, unsigned face, double resolution) {
    const auto& loop   = shell.loops_[shell.faces_[face].first_];
    const auto& source = g.surfaces_[face];
    auto        wall   = std::get<AxialForm>(*source.Form());
    if (wall.radius_ != wall.end_radius_) {
        return false;
    }
    const auto point  = [&](unsigned id) { return shell.vertices_[shell.uses_[id].vertex_]; };
    const auto height = [&](unsigned id) { return glm::dot(point(id) - wall.origin_, wall.z_); };
    const auto last   = loop.first_ + loop.size_;
    // When both decks have two corners, only the full-width arc can span
    // every longitude. Its chord is longer for sweeps up to a half turn.
    unsigned base   = last;
    bool     flip   = false;
    double   widest = 0.;
    for (int pass = 0; pass < 2; ++pass) {
        const auto level  = pass ? wall.height_ : 0.;
        unsigned   onBase = 0, candidate = last;
        for (unsigned id = loop.first_; id < last; ++id) {
            if (std::abs(height(id) - level) <= resolution) {
                ++onBase;
                if (std::abs(height(shell.uses_[id].next_) - level) <= resolution) {
                    candidate = id;
                }
            }
        }
        if (onBase == 2 && candidate != last) {
            const auto chord = glm::length(point(candidate) - point(shell.uses_[candidate].next_));
            if (chord > widest) {
                widest = chord;
                base   = candidate;
                flip   = pass != 0;
            }
        }
    }
    if (flip) {
        wall.origin_ += wall.height_ * wall.z_;
        wall.z_ = -wall.z_;
    }
    if (base == last) {
        return false;
    }
    const auto reversed = bool(g.reversed_[face]);
    const auto end      = shell.uses_[base].next_;
    const auto a        = reversed ? end : base;
    const auto b        = reversed ? base : end;
    const auto x        = glm::normalize(point(a) - wall.origin_ - height(a) * wall.z_);
    wall.x_             = x;
    const auto sweep    = WallUV(wall, point(b), kProfileBase).x;
    if (!(sweep * wall.radius_ > 8. * resolution && sweep <= std::numbers::pi + 1e-11)) {
        return false;
    }
    wall.x_ = -std::cos(.5 * sweep) * x - std::sin(.5 * sweep) * glm::cross(wall.z_, x);
    if (glm::distance(wall.x_, source.LinearSupport()->x_) > 1e-14 ||
        glm::dot(wall.z_, source.LinearSupport()->z_) < 0.) {
        const auto* roll  = flip ? nullptr : RollChart::Find(source);
        g.surfaces_[face] = roll ? roll->Bind(wall) : Surface::Axial(wall);
        if (!g.surfaces_[face]) {
            return false;
        }
    }
    const auto& placed = std::get<AxialForm>(*g.surfaces_[face].Form());
    for (unsigned id = loop.first_; id < last; ++id) {
        shell.uses_[id].uv_ = WallUV(placed, point(id), kProfileBase);
    }
    const auto threshold = resolution / wall.radius_;
    const auto sense     = reversed ? -1. : 1.;
    double     rise      = 0.;
    for (unsigned id = base;;) {
        const auto& use      = shell.uses_[id];
        const auto  delta    = shell.uses_[use.next_].uv_ - use.uv_;
        const bool  vertical = std::abs(delta.x) <= threshold;
        const auto  role     = id == base ? kProfileBase : vertical ? kProfileRise : kProfileArc;
        const auto& curve    = *g.curves_[use.edge_];
        if (vertical) {
            if (curve.Controls().size() != 2 || !(std::abs(delta.y) > resolution) ||
                rise * delta.y < 0. || (id == end && delta.y < 0.) ||
                (use.next_ == base && delta.y > 0.)) {
                return false;
            }
            rise = delta.y;
        } else {
            if (id == end || use.next_ == base || (id != base && sense * delta.x >= -threshold)) {
                return false;
            }
            rise = 0.;
        }
        const auto& space = curve.Space();
        const auto  knots = space.Knots();
        for (auto i = space.Degree() + 1; i < space.Count(); ++i) {
            if (knots[i] == knots[i - space.Degree()]) {
                return false;
            }
        }
        const auto spans = curve.BezierPieces();
        if (spans.empty()) {
            return false;
        }
        auto&      gap = g.maps_[id].gap_;
        const bool forward =
            (vertical ? delta.y > 0. : delta.x > 0.) == (shell.edges_[use.edge_].x == id);
        const auto  pair     = shell.edges_[use.edge_];
        const auto  mate     = pair.x == id ? pair.y : pair.x;
        const auto  neighbor = shell.loops_[shell.uses_[mate].loop_].face_;
        const auto* band     = g.Band(neighbor);
        double      limit    = .001;
        if (role == kProfileArc) {
            if (band && g.sides_[mate] >= 2) {
                limit = std::min(.005, g.tolerances_[use.edge_]);
            } else if (std::get_if<AxialForm>(g.surfaces_[neighbor].Form())) {
                /*
                 * An intersector cubic is shared by both cylinders. Certify its complete
                 * Bernstein hull on each wall within the original fillet zone.
                 */
                limit = 4.e-5;
            }
        }
        for (const auto& span : spans) {
            if (!ProfileSpan(span, placed, role, forward, resolution, gap, 6, limit)) {
                return false;
            }
        }
        if (role == kProfileBase && gap > 4. * resolution) {
            return false;
        }
        g.sides_[id]             = role;
        g.gap_                   = std::max(g.gap_, gap);
        g.tolerances_[use.edge_] = std::max(g.tolerances_[use.edge_], 3. * gap);
        id                       = use.next_;
        if (id == base) {
            return true;
        }
    }
}

/**
 * @brief Associates a wall edge with its exact angular or height coordinate.
 * @param shell Complete spatial edges.
 * @param geometry Candidate tables.
 * @param wall Support whose seam is clear of both rails.
 * @param use Oriented edge index.
 * @param forward Native coordinate increases along the spatial curve.
 * @param resolution Local roundoff limit.
 * @return True when all knots and span interiors are valid.
 */
bool BindSide(
    Boundary&        shell,
    TrimGeometry&    geometry,
    const AxialForm& wall,
    unsigned         use,
    bool             forward,
    double           resolution) {
    auto&       u     = shell.uses_[use];
    const auto& edge  = *geometry.curves_[u.edge_];
    const auto  side  = geometry.sides_[use];
    const auto  knots = edge.Space().Knots();
    for (auto i = edge.Space().Degree() + 1; i < edge.Space().Count(); ++i) {
        if (knots[i] == knots[i - edge.Space().Degree()]) {
            return false;
        }
    }
    const auto pieces = edge.BezierPieces();
    auto&      map    = geometry.maps_[use];
    if (pieces.empty()) {
        return false;
    }
    const auto coordinate = side < 2 ? 0u : 1u;
    map.nodes_.reserve(pieces.size() + 1);
    for (const auto& piece : pieces) {
        const auto range = piece.Space().Range();
        const auto row   = piece.Controls();
        const auto a     = WallUV(wall, Point(row.front()) / row.front().w, side);
        const auto b     = WallUV(wall, Point(row.back()) / row.back().w, side);
        if (!CheckSpan(piece, wall, side, forward, resolution, map.gap_)) {
            return false;
        }
        if (map.nodes_.empty()) {
            map.nodes_.emplace_back(range.x, a[coordinate]);
            geometry.transverse_[use][forward ? 0 : 1] = a[1 - coordinate];
        } else if (!(std::abs(map.nodes_.back().y - a[coordinate]) <=
                     resolution / (coordinate ? 1. : std::min(wall.radius_, wall.end_radius_)))) {
            return false;
        }
        map.nodes_.emplace_back(range.y, b[coordinate]);
        geometry.transverse_[use][forward ? 1 : 0] = b[1 - coordinate];
    }
    if (side >= 2) {
        map.nodes_.front().y = forward ? 0. : wall.height_;
        map.nodes_.back().y  = forward ? wall.height_ : 0.;
    }
    for (std::size_t j = 1; j < map.nodes_.size(); ++j) {
        const auto delta = map.nodes_[j].y - map.nodes_[j - 1].y;
        if (!(forward ? delta > 0. : delta < 0.)) {
            return false;
        }
    }
    geometry.gap_                 = std::max(geometry.gap_, map.gap_);
    geometry.tolerances_[u.edge_] = std::max(geometry.tolerances_[u.edge_], 3. * map.gap_);
    u.uv_                         = WallUV(wall, shell.vertices_[u.vertex_], side);
    return true;
}
}

/**
 * @brief Verifies every positive rational span of an oriented rim.
 * @param curve Spatial arc.
 * @param wall Frame centered at the rim.
 * @param forward Expected sense.
 * @param resolution Axial clearance.
 * @param gap Maximum distance to the circular support.
 * @return True on a monotone circular arc.
 */
bool CheckRim(
    const Curve&     curve,
    const AxialForm& wall,
    bool             forward,
    double           resolution,
    double&          gap) {
    const auto& space = curve.Space();
    const auto  knots = space.Knots();
    if (space.Degree() != 2) {
        return false;
    }
    for (std::size_t i = 3; i < space.Count(); ++i) {
        if (knots[i] == knots[i - 2]) {
            return false;
        }
    }
    const auto spans = curve.BezierPieces();
    return !spans.empty() && std::ranges::all_of(spans, [&](const Curve& span) {
        return CheckSpan(span, wall, 0, forward, resolution, gap);
    });
}

/**
 * @brief Computes seam-free longitude and clamps only the axial end levels.
 * @param wall Periodic analytic support.
 * @param point Position on the spatial trim.
 * @param side Lower rim, upper rim, left rail or right rail.
 * @return Native angular and height coordinates.
 */
glm::dvec2 WallUV(const AxialForm& wall, const Point& point, unsigned side) noexcept {
    const auto angle = Angle(wall, point);
    const auto z     = glm::dot(point - wall.origin_, wall.z_);
    return {
        angle < 0. ? angle + kTurn : angle,
        side < 2 ? side * wall.height_ : std::clamp(z, 0., wall.height_)};
}

/**
 * @brief Reconstructs the directed boundary independently of the loop's first edge.
 * @param shell Candidate shell with edge pairs in curve parameter order.
 * @param geometry Mutable support and edge tables.
 * @param face Index of a single wall ring.
 * @param resolution Local positional uncertainty.
 * @return False for unsupported edges, folds, crossings or excessive defects.
 */
bool BindWall(Boundary& shell, TrimGeometry& geometry, unsigned face, double resolution) {
    const auto& loop   = shell.loops_[shell.faces_[face].first_];
    auto        wall   = std::get<AxialForm>(*geometry.surfaces_[face].Form());
    const auto  height = [&](unsigned id) {
        return glm::dot(shell.vertices_[shell.uses_[id].vertex_] - wall.origin_, wall.z_);
    };
    const bool              reversed = geometry.reversed_[face];
    std::array<unsigned, 4> uses{};
    unsigned                lower = 4;
    for (unsigned k = 0; k < loop.size_; ++k) {
        const auto  id = loop.first_ + k;
        const auto& u  = shell.uses_[id];
        if (!geometry.curves_[u.edge_]) {
            const auto e              = shell.edges_[u.edge_];
            geometry.curves_[u.edge_] = Curve::LineChecked(
                shell.vertices_[shell.uses_[e.x].vertex_],
                shell.vertices_[shell.uses_[e.y].vertex_]);
            if (!geometry.curves_[u.edge_]) {
                return false;
            }
        }
        if (std::abs(height(id)) <= resolution && std::abs(height(u.next_)) <= resolution) {
            lower = k;
        }
    }
    /*
     * A small fillet can have a single curved upper trim and two generators.
     * Its four edges still form a profile when the upper ends differ in height.
     * The ordinary two-rim branch requires two complete constant-height arcs.
     */
    if (loop.size_ > 4) {
        return BindProfile(shell, geometry, face, resolution);
    }
    if (lower != 4) {
        const auto  opposite = loop.first_ + (lower + 2) % 4;
        const auto& use      = shell.uses_[opposite];
        if (std::abs(height(opposite) - height(use.next_)) > resolution &&
            geometry.curves_[use.edge_]->Space().Degree() == 3) {
            return BindProfile(shell, geometry, face, resolution);
        }
    }
    if (lower == 4) {
        return false;
    }
    constexpr std::array kSides{0u, 3u, 1u, 2u};
    for (unsigned k = 0; k < 4; ++k) {
        const auto id       = loop.first_ + (lower + (reversed ? 3 : 1) * k) % 4;
        uses[kSides[k]]     = id;
        geometry.sides_[id] = static_cast<unsigned char>(kSides[k]);
    }
    const auto& top = shell.uses_[uses[1]];
    if (!(std::abs(height(uses[1]) - wall.height_) <= resolution &&
          std::abs(height(top.next_) - wall.height_) <= resolution)) {
        return false;
    }
    const auto& bottom = shell.uses_[uses[0]];
    const auto& a      = shell.vertices_[bottom.vertex_];
    const auto& b      = shell.vertices_[shell.uses_[bottom.next_].vertex_];
    const auto  d      = (reversed ? b : a) - wall.origin_;
    wall.x_            = glm::normalize(d - glm::dot(d, wall.z_) * wall.z_);
    const std::array<const Curve*, 2> rails{
        &*geometry.curves_[shell.uses_[uses[2]].edge_],
        &*geometry.curves_[shell.uses_[uses[3]].edge_]};
    if (!ChooseSeam(wall, rails, reversed ? a : b, resolution)) {
        return false;
    }
    /*
     * A reconstructed shell already owns the selected seam. Reusing that
     * frame keeps exact map comparisons repeatable and avoids a second
     * normalization of an arbitrary unit axis.
     */
    const auto& old   = geometry.surfaces_[face];
    auto        chart = glm::distance(wall.x_, old.LinearSupport()->x_) <=
                         64. * std::numeric_limits<double>::epsilon()
                            ? old
                            : Surface::Axial(wall);
    if (!chart) {
        return false;
    }
    const auto& placed = std::get<AxialForm>(*chart.Form());
    for (unsigned side = 0; side < 4; ++side) {
        const auto id       = uses[side];
        const auto positive = (side == 0 || side == 3) != reversed;
        const auto forward  = id == shell.edges_[shell.uses_[id].edge_].x;
        if (!BindSide(shell, geometry, placed, id, forward == positive, resolution)) {
            return false;
        }
    }
    geometry.surfaces_[face] = std::move(chart);
    return true;
}

}
