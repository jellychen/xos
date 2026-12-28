/**
 * @file edge-patch.cc
 * @brief Selects one closed rim and caps it on a fitted or retained plane.
 * @details Adapted from SolidCore fill and surfaces and NVIDIA SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "held-kernel.h"
#include "planar-edit.h"
#include "solid/affine/orthogonal.h"
#include "solid/runtime/work-scope.h"
#include "solid/topo/trim-geometry.h"

#include <algorithm>
#include <cmath>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <limits>
#include <type_traits>

namespace XOS::TS::Solid {
namespace {
using Index              = std::uint32_t;
using Point              = glm::dvec3;
constexpr auto kMissing  = PlanarHistory::generated_;
constexpr auto kInfinity = std::numeric_limits<double>::infinity();

/**
 * @brief Reads a retained boundary or a sweep without expanding it into a triangle mesh.
 */
struct RimSource {
    /**
     * @brief Native owner and optional selection, or a sweep with its own incidence.
     */
    const Body*       body_;
    const Topology*   domain_;
    const SweptSheet* sweep_;

    /**
     * @brief Reads the edge count in local pick order.
     * @return Number of available curves.
     */
    std::size_t Size() const noexcept {
        return domain_ ? domain_->Edges().Ids().size() : body_->Shell().edges_.size();
    }

    /**
     * @brief Reads the vertex count in the same domain as the edge endpoints.
     * @return Number of local vertices.
     */
    std::size_t Vertices() const noexcept {
        return domain_ ? domain_->Vertices().Ids().size() : body_->Shell().vertices_.size();
    }

    /**
     * @brief Reads the two endpoints in increasing curve parameter order.
     * @param edge Local edge.
     * @return Local vertex indices.
     */
    glm::uvec2 Ends(Index edge) const noexcept {
        if (!domain_) {
            return *body_->EdgeVertices(edge);
        }
        const auto pair = *domain_->EdgeVertices(edge);
        return {pair[0], pair[1]};
    }

    /**
     * @brief Computes the SolidCore pick radius on the visible vertices.
     * @return Five percent of the diagonal plus the absolute pick floor.
     */
    double Reach() const noexcept {
        Point      low(kInfinity), high(-kInfinity);
        const auto count = Vertices();
        for (std::size_t i = 0; i < count; ++i) {
            const auto p =
                sweep_ ? *sweep_->VertexPoint(i)
                       : body_->Shell().vertices_[domain_ ? domain_->Vertices().Ids()[i] : i];
            low  = glm::min(low, p);
            high = glm::max(high, p);
        }
        const double size = glm::distance(low, high);
        return 0.05 * (size > 0. && std::isfinite(size) ? size : 1.) + 1.e-6;
    }

    /**
     * @brief Maps an edge to its underlying solid before sampling.
     * @param edge Local index on a solid or retained selection.
     * @return Immutable curve sharing any native spline storage.
     */
    HeldCurve Native(Index edge) const noexcept {
        return *body_->EdgeCurve(domain_ ? domain_->Edges().Ids()[edge] : edge);
    }

    /**
     * @brief Copies only chosen curves and keeps rational forms even for named circles.
     * @param edge Local index.
     * @return Original spline or an implicit segment converted with the SMLib line constructor.
     */
    std::optional<Curve> Geometry(Index edge) const {
        if (sweep_) {
            return sweep_->EdgeCurve(edge);
        }
        const auto exact = Native(edge).Exact();
        if (const auto spline = exact.Parameters()) {
            return *spline;
        }
        const auto& line = std::get<SpatialLine>(exact.curve_);
        return Curve::LineFromVector(line[0], line[1] - line[0]);
    }
};

/**
 * @brief Refines the nearest interior sample using SolidCore's bounded golden search.
 * @param curve Native curve evaluator.
 * @param range Original parameter range.
 * @param point Query in world coordinates.
 * @param best Closest of the 65 coarse samples, or negative to search here.
 * @return Parameter and distance, with infinite distance for an endpoint or failed evaluation.
 */
template <class Evaluator>
glm::dvec2 Refine(const Evaluator& curve, glm::dvec2 range, Point point, int best) {
    const auto at       = [&](int k) { return range.x + (range.y - range.x) * k / 64.; };
    const auto distance = [&](double t) {
        const auto p = curve.Point(t);
        return p ? glm::distance(*p, point) : kInfinity;
    };
    if (best < 0) {
        double gap = kInfinity;
        for (int k = 0; k <= 64; ++k) {
            const auto d = distance(at(k));
            if (d < gap) {
                gap  = d;
                best = k;
            }
        }
        if (best < 0) {
            return {range.x, kInfinity};
        }
    }
    double       low = at(std::max(0, best - 1)), high = at(std::min(64, best + 1));
    const double ratio = 0.5 * (std::sqrt(5.) - 1.);
    for (int i = 0; i < 80; ++i) {
        const double x = high - ratio * (high - low), y = low + ratio * (high - low);
        if (distance(x) < distance(y)) {
            high = y;
        } else {
            low = x;
        }
    }
    const double t = 0.5 * (low + high);
    return {t, t > range.x && t < range.y ? distance(t) : kInfinity};
}

/**
 * @brief Shares one sample grid across all picks while keeping ties in local edge order.
 * @param curve Native curve evaluator.
 * @param range Parameter bounds.
 * @param edge Current local id.
 * @param at Query points.
 * @param tolerance Positive for exact free-edge queries, zero for ordinary picks.
 * @param gaps Best distances in query order.
 * @param ids Best edge ids in query order.
 */
template <class Evaluator>
void Measure(
    const Evaluator&       curve,
    glm::dvec2             range,
    Index                  edge,
    std::span<const Point> at,
    double                 tolerance,
    std::span<double>      gaps,
    std::span<Index>       ids) {
    const int             count = tolerance > 0. ? 64 : 32;
    std::array<Point, 65> samples;
    Point                 low(kInfinity), high(-kInfinity);
    for (int k = 0; k <= count; ++k) {
        const auto p = curve.Point(range.x + (range.y - range.x) * k / count);
        samples[k]   = p.value_or(Point(kInfinity));
        if (p) {
            low  = glm::min(low, *p);
            high = glm::max(high, *p);
        }
    }
    /*
     * The ordinary search never leaves the sample box. Refined searches may leave
     * it on curved spans. Only a straight segment is bounded by its endpoints.
     */
    bool bounded = !tolerance;
    if (tolerance) {
        if constexpr (std::is_same_v<Evaluator, HeldCurve>) {
            bounded = curve.Kind() == EdgeKind::LINE;
        } else {
            bounded = curve.Controls().size() == 2;
        }
        const Point padding = 32. * std::numeric_limits<double>::epsilon() *
                              glm::max(Point(1.), glm::max(glm::abs(low), glm::abs(high)));
        low -= padding;
        high += padding;
    }
    for (std::size_t i = 0; i < at.size(); ++i) {
        if (gaps[i] == 0.) {
            continue;
        }
        if (bounded) {
            const double bound = glm::distance(glm::clamp(at[i], low, high), at[i]);
            if (bound >= gaps[i] || (tolerance && bound > tolerance)) {
                continue;
            }
        }
        int    best = 0;
        double gap  = kInfinity;
        for (int k = 0; k <= count; ++k) {
            const double d = glm::distance(at[i], samples[k]);
            if (d < gap) {
                best = k;
                gap  = d;
            }
        }
        if (tolerance && gap < kInfinity) {
            const auto near = Refine(curve, range, at[i], best);
            gap             = std::min(
                {near.y, glm::distance(at[i], samples[0]), glm::distance(at[i], samples[64])});
        }
        if (gap < gaps[i]) {
            gaps[i] = gap;
            ids[i]  = edge;
        }
    }
}

/**
 * @brief Rejects branches, open chains and disjoint cycles using two incident slots per vertex.
 * @param source Local topology.
 * @param picks Selected edges in point order, with possible duplicates.
 * @return One cycle beginning in the native direction of the last distinct pick.
 */
std::vector<Index> Cycle(const RimSource& source, std::span<const Index> picks) {
    std::vector<glm::uvec2>    links(source.Vertices(), glm::uvec2(kMissing));
    std::vector<unsigned char> seen(source.Size());
    Index                      first = kMissing;
    std::size_t                count = 0;
    for (const auto edge : picks) {
        if (edge == kMissing) {
            return {};
        }
        if (seen[edge]) {
            continue;
        }
        seen[edge] = 1;
        first      = edge;
        ++count;
        const auto ends = source.Ends(edge);
        for (auto vertex : {ends.x, ends.y}) {
            auto& link = links[vertex];
            if (link.y != kMissing) {
                return {};
            }
            (link.x == kMissing ? link.x : link.y) = edge;
        }
    }
    std::vector<Index> chain;
    chain.reserve(count);
    chain.push_back(first);
    const auto ends    = source.Ends(first);
    auto       current = ends.y;
    while (current != ends.x) {
        const auto link = links[current];
        if (link.y == kMissing || chain.size() == count) {
            return {};
        }
        const auto edge = link.x == chain.back() ? link.y : link.x;
        const auto pair = source.Ends(edge);
        current         = pair.x == current ? pair.y : pair.x;
        chain.push_back(edge);
    }
    if (chain.size() != count) {
        return {};
    }
    return chain;
}

/**
 * @brief Resolves one cycle under the ordinary or supported pick rules.
 * @param source Solid or sheet in local order.
 * @param at Points selecting the rim.
 * @param tolerance Zero for the ordinary sampled pick, positive for free edges only.
 * @return Selected edge sequence or empty on failure.
 */
std::vector<Index> PickRim(const RimSource& source, std::span<const Point> at, double tolerance) {
    const auto count = source.Size();
    if (at.empty() || at.size() > (tolerance ? 4096u : 10000u) || !count ||
        (tolerance && count > 5000000 / at.size()) || WorkScope::Cancelled()) {
        return {};
    }
    for (const auto p : at) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            return {};
        }
    }
    const double reach = tolerance ? tolerance : source.Reach();
    /*
     * No candidate outside reach can win a valid selection. Leave the exact
     * endpoint of the allowed interval eligible under strict comparisons.
     */
    std::vector<double> gaps(at.size(), std::nextafter(reach, kInfinity));
    std::vector<Index>  ids(at.size(), kMissing);
    for (Index edge = 0; edge < count; ++edge) {
        if (WorkScope::Cancelled()) {
            return {};
        }
        if (tolerance && source.domain_->EdgeUses(edge)->size() != 1) {
            continue;
        }
        if (source.sweep_) {
            const auto curve = source.sweep_->EdgeCurve(edge);
            if (!curve) {
                return {};
            }
            Measure(*curve, curve->Space().Range(), edge, at, tolerance, gaps, ids);
        } else {
            const auto curve = source.Native(edge);
            Measure(curve, curve.Interval(), edge, at, tolerance, gaps, ids);
        }
    }
    if (*std::max_element(gaps.begin(), gaps.end()) > reach) {
        return {};
    }
    return Cycle(source, ids);
}

/**
 * @brief Checks final incidence before publishing any history to the caller.
 * @param patch Staged planar geometry.
 * @param chain Source edge numbers in the order supplied to the plane constructor.
 * @param face Source support id or the generated marker.
 * @param reverse Expected traversal relative to the picked cycle for a retained support.
 * @param history Optional destination.
 * @return Single face with exactly one closed rim, or no result.
 */
std::optional<PlanarSheet> Commit(
    std::optional<PlanarSheet> patch,
    std::span<const Index>     chain,
    Index                      face,
    std::optional<bool>        reverse,
    PlanarHistory*             history) {
    if (!patch) {
        return {};
    }
    const auto& top   = patch->Incidence();
    const auto  ids   = top.Edges().Ids();
    const auto  loops = top.FaceLoops(0);
    if (!top.IsSheet() || top.Faces().Ids().size() != 1 || ids.size() != chain.size() || !loops ||
        loops->size() != 1 || loops->front().index() != 0) {
        return {};
    }
    const auto& rim = std::get<0>(loops->front());
    if (rim.size() != chain.size()) {
        return {};
    }
    if (reverse) {
        for (std::size_t j = 0; j < rim.size(); ++j) {
            const std::size_t index = *reverse ? rim.size() - 1 - j : j;
            if (ids[rim[j].first] != index || (index == 0 && rim[j].second == *reverse)) {
                return {};
            }
        }
    }
    PlanarHistory step;
    if (history) {
        step.faces_.push_back(face);
        step.edges_.reserve(chain.size());
        for (const auto id : ids) {
            step.edges_.push_back(chain[id]);
        }
    }
    if (WorkScope::Cancelled()) {
        return {};
    }
    if (history) {
        *history = std::move(step);
    }
    return patch;
}

/**
 * @brief Fits an independent planar face without substituting a sampled polyline.
 * @param source Body or sheet.
 * @param at Rim picks.
 * @param history Optional generated face and inherited edges.
 * @return Planar face on success.
 */
std::optional<PlanarSheet>
Fit(const RimSource& source, std::span<const Point> at, PlanarHistory* history) {
    const auto chain = PickRim(source, at, 0.);
    if (chain.empty()) {
        return {};
    }
    std::vector<Curve> curves;
    curves.reserve(chain.size());
    for (const auto id : chain) {
        auto edge = source.Geometry(id);
        if (!edge) {
            return {};
        }
        curves.emplace_back(std::move(*edge));
    }
    return Commit(
        Detail::PlanarEdit::FitRim(std::move(curves), nullptr), chain, kMissing, {}, history);
}

/**
 * @brief Matches the first edge's midpoint and tangent to the outer support loop.
 * @param body Support owner.
 * @param face Native face index.
 * @param first First rim curve in increasing parameter direction.
 * @param tolerance Maximum allowed distance.
 * @return Whether to reverse the cycle or no value on a missing or singular match.
 */
std::optional<bool> ReverseRim(const Body& body, Index face, const Curve& first, double tolerance) {
    const auto range = first.Space().Range();
    const auto jet   = first.Jet(0.5 * (range.x + range.y), 1);
    const auto loops = body.FaceLoops(face);
    if (!jet || loops.empty()) {
        return {};
    }
    const auto& shell    = body.Shell();
    const auto& boundary = loops.front();
    double      best = kInfinity, turn = 0.;
    for (Index k = 0; k < boundary.size_; ++k) {
        const auto use   = boundary.first_ + k;
        const auto id    = shell.uses_[use].edge_;
        const auto curve = body.EdgeCurve(id);
        if (!curve || WorkScope::Cancelled()) {
            return {};
        }
        const auto near = Refine(*curve, curve->Interval(), (*jet)[0], -1);
        if (near.y < best) {
            const auto direction = curve->Tangent(near.x);
            if (direction) {
                best = near.y;
                turn = glm::dot((*jet)[1], shell.edges_[id].x == use ? *direction : -*direction);
            }
        }
    }
    if (best > tolerance || !std::isfinite(turn) || std::abs(turn) < 1.e-20) {
        return {};
    }
    return turn < 0.;
}

/**
 * @brief Retrims a retained plane only when the rim follows its boundary.
 * @param source Sheet in local edge order.
 * @param at Free-edge picks.
 * @param support Retained support owner.
 * @param face Local support face.
 * @param tolerance Maximum pick, orientation match and plane distance.
 * @param history Optional two-source lineage.
 * @return Independent cap without modifying the sheet or its support.
 */
std::optional<PlanarSheet> Cap(
    const RimSource&       source,
    std::span<const Point> at,
    SheetView              support,
    std::size_t            face,
    double                 tolerance,
    PlanarHistory*         history) {
    const auto ref = support.Face(face);
    if (!ref || !(tolerance >= 1.e-9 && tolerance <= 1.) || WorkScope::Cancelled()) {
        return {};
    }
    const auto& owner = support.Source().Native();
    const auto  exact = owner.ExactFace(ref->first);
    if (!exact) {
        return {};
    }
    const auto  surface = exact->Parameters();
    const auto* plane   = std::get_if<PlaneForm>(surface.Form());
    if (!plane) {
        return {};
    }
    PlanarChart chart;
    auto&       frame = chart.frame_;
    frame             = *plane;
    chart.scale_      = {glm::length(frame.du_), glm::length(frame.dv_)};
    if (!Detail::Unitize(frame.du_) || !Detail::Unitize(frame.dv_) ||
        std::abs(glm::dot(frame.du_, frame.dv_)) > 1.e-12) {
        return {};
    }
    /*
     * Integrate from the original support's lower V boundary. On the bottom
     * of an extrusion this can be negative even though the frame is orthogonal.
     */
    chart.minimum_v_ = kInfinity;
    for (const auto& loop : owner.FaceLoops(ref->first)) {
        for (Index j = 0; j < loop.size_; ++j) {
            chart.minimum_v_ =
                std::min(chart.minimum_v_, owner.Shell().uses_[loop.first_ + j].uv_.y);
        }
    }
    const auto& geometry = owner.Shell().geometry_;
    if (ref->second != (geometry && geometry->reversed_[ref->first])) {
        frame.du_ = -frame.du_;
    }
    const auto normal = glm::cross(frame.du_, frame.dv_);
    const auto chain  = PickRim(source, at, tolerance);
    if (chain.empty()) {
        return {};
    }
    std::vector<Curve> curves;
    curves.reserve(chain.size());
    for (const auto edge : chain) {
        auto curve = source.Geometry(edge);
        if (!curve) {
            return {};
        }
        for (const auto& pole : curve->Controls()) {
            if (!(pole.w > 0.) ||
                !(std::abs(glm::dot(Point(pole) / pole.w - frame.origin_, normal)) <= tolerance)) {
                return {};
            }
        }
        curves.push_back(std::move(*curve));
    }
    const auto reverse = ReverseRim(owner, ref->first, curves.front(), tolerance);
    if (!reverse) {
        return {};
    }
    return Commit(
        Detail::PlanarEdit::FitRim(std::move(curves), &chart),
        chain,
        Index(face),
        *reverse != ref->second,
        history);
}
}

/**
 * @brief Fits one planar patch through picked edges of a solid or a selected sheet.
 * @param body Immutable input, with edge numbers local to this selection.
 * @param at World points selecting one closed unbranched loop, in any order.
 * @param history Optional output-to-input edge map. The face is new.
 * @return Independent face or no value for nonplanar or unsafe boundaries.
 */
std::optional<PlanarSheet>
HeldKernel::PatchEdges(SheetView body, std::span<const glm::dvec3> at, PlanarHistory* history) {
    const RimSource source{
        &body.Source().Native(), body.sheet_ ? &body.sheet_->Incidence() : nullptr, nullptr};
    return Fit(source, at, history);
}

/**
 * @brief Fits one planar patch through picked edges of an uncapped sweep.
 * @param body Immutable input, with edge numbers local to this selection.
 * @param at World points selecting one closed unbranched loop, in any order.
 * @param history Optional output-to-input edge map. The face is new.
 * @return Independent face or no value for nonplanar or unsafe boundaries.
 */
std::optional<PlanarSheet> HeldKernel::PatchEdges(
    const SweptSheet&           body,
    std::span<const glm::dvec3> at,
    PlanarHistory*              history) {
    const RimSource source{nullptr, &body.Incidence(), &body};
    return Fit(source, at, history);
}

/**
 * @brief Caps one free rim of a retained selection on an existing plane.
 * @param body Immutable source of the rim.
 * @param at World points on one free cycle.
 * @param support Owner of the support face.
 * @param face Local face index in the support selection.
 * @param tolerance Maximum selection and plane distance in [1e-9,1] model units.
 * @param history Optional local edge ids from body and face id from support.
 * @return Separate planar cap or no value on an unresolved pick, support or trim.
 */
std::optional<PlanarSheet> HeldKernel::PatchEdgesOnFace(
    SheetView                   body,
    std::span<const glm::dvec3> at,
    SheetView                   support,
    std::size_t                 face,
    double                      tolerance,
    PlanarHistory*              history) {
    if (!body.sheet_) {
        return {};
    }
    const RimSource source{&body.Source().Native(), &body.sheet_->Incidence(), nullptr};
    return Cap(source, at, support, face, tolerance, history);
}

/**
 * @brief Caps one free rim of an uncapped sweep on an existing plane.
 * @param body Immutable source of the rim.
 * @param at World points on one free cycle.
 * @param support Owner of the support face.
 * @param face Local face index in the support selection.
 * @param tolerance Maximum selection and plane distance in [1e-9,1] model units.
 * @param history Optional local edge ids from body and face id from support.
 * @return Separate planar cap or no value on an unresolved pick, support or trim.
 */
std::optional<PlanarSheet> HeldKernel::PatchEdgesOnFace(
    const SweptSheet&           body,
    std::span<const glm::dvec3> at,
    SheetView                   support,
    std::size_t                 face,
    double                      tolerance,
    PlanarHistory*              history) {
    const RimSource source{nullptr, &body.Incidence(), &body};
    return Cap(source, at, support, face, tolerance, history);
}

}
