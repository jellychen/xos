/**
 * @file planar-sheet.cc
 * @brief Builds oriented trimmed faces on a shared plane.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "planar-sheet.h"
#include "plane-drop.h"
#include "section.h"
#include "sheet-boundary.h"
#include "trim-trace.h"
#include "solid/curve/plane-section.h"

#include <algorithm>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using Rings = std::vector<std::vector<glm::dvec2>>;
using Cycle = Detail::PlaneLoops::Cycle;

/**
 * @brief Projects homogeneous poles while retaining weights and the native parameter interval.
 * @param curve Spatial edge.
 * @param forward Oriented traversal.
 * @param chart Shared plane.
 * @param bounded Use the single-face drop rules on a newly fitted unit domain.
 * @return Projected spline or no value on an invalid knot reversal.
 */
std::optional<UVSpline>
Project(const Curve& curve, bool forward, const PlanarChart& chart, bool bounded) {
    std::vector<glm::dvec3> poles;
    poles.reserve(curve.Controls().size());
    for (const auto p : curve.Controls()) {
        auto uv = Detail::SheetPoint(chart, glm::dvec3(p) / p.w) / chart.scale_;
        if (bounded) {
            const auto limited = glm::clamp(uv, glm::dvec2(0.), glm::dvec2(1.));
            if (glm::length((limited - uv) * chart.scale_) > ZoneTolerance()) {
                return Detail::DropPlaneTrim(curve, forward, chart);
            }
            uv = limited;
        }
        poles.emplace_back(uv * p.w, p.w);
    }
    if (bounded && poles.size() == 2 && poles[0].z == 1. && poles[1].z == 1.) {
        /*
         * DropCurve unitizes the projected displacement before the bounded
         * line constructor normalizes it again and evaluates the final pole.
         */
        const auto a     = glm::dvec2(poles[0]);
        const auto delta = glm::dvec2(poles[1]) - a;
        const auto scale = glm::length(delta);
        if (!(scale > 1.e-12)) {
            return {};
        }
        const auto unit = delta / scale;
        poles[1]        = glm::dvec3(a + (unit / glm::length(unit)) * scale, 1.);
    }
    if (forward) {
        return UVSpline::Rational(curve.Space().Knots(), poles);
    }
    const auto reverse = curve.ReversedChecked();
    if (!reverse) {
        return {};
    }
    std::ranges::reverse(poles);
    return UVSpline::Rational(reverse->Space().Knots(), poles);
}

/**
 * @brief Orders outer cycles by decreasing area and verifies nested loop ownership.
 * @param edges Input edges.
 * @param loops Fitted plane with oriented cycles.
 * @param parent Immediate enclosing cycle per loop.
 * @param areas Signed areas before winding normalization.
 * @return True for disjoint cycles with consistent containment.
 */
bool Classify(
    std::span<const Curve>    edges,
    const Detail::PlaneLoops& loops,
    std::vector<unsigned>&    parent,
    std::vector<double>&      areas) {
    Rings                   rings(loops.cycles_.size());
    std::vector<glm::dvec3> samples;
    std::size_t             total  = 0;
    bool                    curved = false;
    for (std::size_t i = 0; i < rings.size(); ++i) {
        auto& ring = rings[i];
        for (const auto& [id, forward] : loops.cycles_[i]) {
            const auto& edge  = edges[id];
            const auto  poles = edge.Controls();
            if (poles.size() == 2) {
                const auto p = forward ? poles.front() : poles.back();
                ring.push_back(Detail::SheetPoint(loops.chart_, glm::dvec3(p) / p.w));
                continue;
            }
            curved = true;
            if (!Detail::TraceTrim(edge, samples)) {
                return false;
            }
            if (!forward) {
                std::ranges::reverse(samples);
            }
            samples.pop_back();
            if (total + ring.size() + samples.size() > 262144) {
                return false;
            }
            for (const auto p : samples) {
                ring.push_back(Detail::SheetPoint(loops.chart_, p));
            }
        }
        total += ring.size();
    }
    const auto scale  = loops.chart_.scale_.x;
    const auto margin = 2. * loops.residual_ + scale * 1.e-13;
    if (!Detail::NestLoops(rings, margin, parent, areas)) {
        return false;
    }
    if (!curved) {
        return true;
    }

    /*
     * Reject an angular trace whose nesting changes under control-hull refinement.
     */
    std::vector<unsigned> verified;
    std::vector<double>   signs;
    for (double divisor : {256., 4096., 65536.}) {
        double error = 0.;
        if (!Detail::SheetBoundary(
                edges, loops.chart_, loops.cycles_, scale / divisor, rings, error)) {
            continue;
        }
        if (Detail::NestLoops(rings, margin + 2. * error, verified, signs)) {
            return parent == verified && std::ranges::equal(areas, signs, [](double a, double b) {
                       return (a < 0.) == (b < 0.);
                   });
        }
    }
    return false;
}

/**
 * @brief Normalizes a directed edge cycle to the material side of a sheet.
 * @param uses Edge references to reorient.
 * @param reverse Whether to invert traversal.
 * @param keepStart Keep the first edge for single-face construction and islands.
 */
void Orient(Cycle& uses, bool reverse, bool keepStart) {
    if (reverse) {
        std::ranges::reverse(uses);
        for (auto& use : uses) {
            use.second = !use.second;
        }
    }
    if (!keepStart) {
        std::rotate(uses.begin(), uses.end() - 1, uses.end());
    }
}
}

/**
 * @brief Orders coplanar curves and constructs one face for each even nesting level.
 * @param curves Unordered lines, circular arcs and clamped positive-weight splines.
 * @return Checked open sheet or no value for ambiguous, crossing or unsupported boundaries.
 */
std::optional<PlanarSheet> PlanarFaces(std::span<const PlacedSegment> curves) {
    if (curves.empty() || curves.size() > 16384) {
        return {};
    }
    std::vector<Curve> edges;
    edges.reserve(curves.size());
    for (const auto& input : curves) {
        /*
         * The spatial line constructor records the sum of the anchor and displacement.
         */
        const auto* line = std::get_if<SpatialLine>(&input);
        auto        edge = line ? Curve::LineFromVector(line->front(), line->back() - line->front())
                                : SegmentSpline(input);
        if (!edge) {
            return {};
        }
        edges.push_back(std::move(*edge));
    }
    return PlanarSheet::Build(std::move(edges), nullptr);
}

/**
 * @brief Builds bounded faces on a retained chart or fits a new support.
 * @param edges Spatial curves in input order.
 * @param support Existing chart to preserve, or null to infer a plane.
 * @param single Preserve the start used by MakeFaceWithCurves for one planar face.
 * @return Checked sheet or no value if projection or nesting fails.
 */
std::optional<PlanarSheet>
PlanarSheet::Build(std::vector<Curve> edges, const PlanarChart* support, bool single) {
    if (edges.empty() || edges.size() > 16384) {
        return {};
    }
    PlanarSheet sheet;
    sheet.edges_          = std::move(edges);
    sheet.natural_domain_ = !support;

    Detail::PlaneLoops    loops;
    std::vector<unsigned> parent;
    std::vector<double>   areas;
    if (!loops.Order(sheet.edges_, support) || !Classify(sheet.edges_, loops, parent, areas)) {
        return {};
    }
    sheet.chart_                = loops.chart_;
    sheet.corners_              = loops.corners_;
    sheet.residual_             = loops.residual_;
    const auto            count = unsigned(parent.size());
    std::vector<unsigned> order(count), depth(count);
    std::iota(order.begin(), order.end(), 0u);
    std::stable_sort(order.begin(), order.end(), [&](unsigned a, unsigned b) {
        return std::abs(areas[a]) > std::abs(areas[b]);
    });
    std::vector<std::vector<unsigned>> children(count);
    for (unsigned i = 0; i < count; ++i) {
        if (parent[i] != count) {
            children[parent[i]].push_back(i);
        }
    }

    /*
     * Paired endpoints share a vertex ID even when the edge runs backwards.
     */
    HeldTopology held;
    auto&        region = held.regions_.emplace_back();
    held.edges_.reserve(sheet.edges_.size());
    const auto vertex = [&](unsigned i) { return std::min(i, loops.mate_[i]); };
    for (unsigned i = 0; i < sheet.edges_.size(); ++i) {
        held.edges_.emplace_back(
            i, std::array<HeldTopology::Id, 2>{vertex(2 * i), vertex(2 * i + 1)});
    }
    for (auto i : order) {
        if (parent[i] != count) {
            depth[i] = depth[parent[i]] + 1;
        }
        if (depth[i] % 2) {
            continue;
        }
        const auto face = held.faces_.size();
        region.shells_.emplace_back(FaceShell<HeldTopology::Id>{{{face, true}}, {}});
        auto& rings              = held.faces_.emplace_back().second;
        held.faces_.back().first = face;
        auto&      trims         = sheet.trims_.emplace_back();
        const auto append        = [&](unsigned j) {
            auto& cycle = loops.cycles_[j];
            Orient(cycle, (areas[j] < 0.) != (j != i), single || (depth[i] != 0 && j == i));
            for (const auto& [id, forward] : cycle) {
                auto uv = Project(sheet.edges_[id], forward, sheet.chart_, single && !support);
                if (!uv) {
                    return false;
                }
                const auto p       = uv->Controls();
                uv->analytic_line_ = single && p.size() == 2 && p[0].z == 1. && p[1].z == 1.;
                trims.push_back(std::move(*uv));
            }
            rings.emplace_back(std::move(cycle));
            return true;
        };
        if (!append(i) || !std::ranges::all_of(children[i], append)) {
            return {};
        }
    }
    auto topology = Topology::Canonical(held);
    if (!topology || !topology->CheckStructure() || topology->LoopPlaces() != sheet.edges_.size()) {
        return {};
    }
    sheet.topology_ = std::move(*topology);
    return sheet;
}

/**
 * @brief Builds the shared bilinear support.
 * @return Unit-domain control net in U-fast order.
 */
Tensor PlanarSheet::Support() const {
    const auto basis = *Basis::Uniform(1);
    Tensor     net{
            {basis, basis},
            {}
    };
    net.controls_.reserve(4);
    for (auto p : corners_) {
        net.controls_.emplace_back(p, 1.);
    }
    return net;
}

/**
 * @brief Integrates an exterior and its holes using the retained rational trims.
 * @param face Canonical face index.
 * @return Area and centroid, absent for an invalid index or unresolved integration.
 */
std::optional<std::pair<double, glm::dvec3>> PlanarSheet::Properties(std::size_t face) const {
    return chart_.Properties(Trims(face));
}

}
