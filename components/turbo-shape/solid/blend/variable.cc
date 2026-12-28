/**
 * @file variable.cc
 * @brief Joins contact rails, fitted sections and transverse cap trims on a planar stock.
 * @details Adapted from SMLib SmVariableRadiusFS and SmCircularCrossSectionFSG. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "variable.h"

#include "variable-arc.h"
#include "variable-band.h"
#include "variable-cap.h"
#include "variable-chart.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using Point      = glm::dvec3;
using Pair       = glm::uvec2;
using BandTraces = std::vector<std::vector<VariableStation>>;

constexpr unsigned kNone    = std::numeric_limits<unsigned>::max();
constexpr double   kAngular = 1.e-10;

/**
 * @brief Orders directed uses by walking the two-valent interior vertices of an open chain.
 * @param shell Source incidence.
 * @param selected Selected edge indices.
 * @param start Reference for the starting vertex.
 * @return Directed uses in path order or an empty sequence if ambiguous or disconnected.
 */
std::vector<unsigned> Walk(const Boundary& shell, std::span<const unsigned> selected, Point start) {
    std::vector<Pair> adjacency(shell.vertices_.size(), Pair(kNone));
    for (auto edge : selected) {
        if (edge >= shell.edges_.size()) {
            return {};
        }
        const auto pair = shell.edges_[edge];
        for (auto h : {pair.x, pair.y}) {
            auto& slot = adjacency[shell.uses_[h].vertex_];
            if (slot.y != kNone || slot.x == h) {
                return {};
            }
            slot[slot.x != kNone] = h;
        }
    }
    unsigned terminals = 0, cursor = kNone;
    double   best = std::numeric_limits<double>::infinity();
    for (unsigned i = 0; i < adjacency.size(); ++i) {
        const auto slot = adjacency[i];
        if (slot.x != kNone && slot.y == kNone) {
            ++terminals;
            const auto distance = glm::length(shell.vertices_[i] - start);
            if (distance < best) {
                cursor = slot.x;
                best   = distance;
            }
        }
    }
    if (terminals != 2 || cursor == kNone) {
        return {};
    }
    std::vector<unsigned> path;
    path.reserve(selected.size());
    while (cursor != kNone && path.size() < selected.size()) {
        path.push_back(cursor);
        const auto back = shell.uses_[cursor].twin_;
        const auto slot = adjacency[shell.uses_[back].vertex_];
        cursor          = slot.x == back ? slot.y : slot.x;
    }
    return path.size() == selected.size() && cursor == kNone ? std::move(path)
                                                             : std::vector<unsigned>{};
}

/**
 * @brief Computes the outward unit normal of an original planar face.
 * @param face Oriented planar face.
 * @return Positive normalized vector.
 */
Point Normal(const Face& face) {
    return glm::normalize(glm::cross(face.plane_.du_, face.plane_.dv_));
}

/**
 * @brief Constructs a tensor product from the scalar law and one unit-radius section.
 * @param segment Exact restriction of the law to this edge.
 * @param section Unit circular section relative to the edge.
 * @param a Beginning of the straight spine.
 * @param b End of the straight spine.
 * @return Native band with U along the original edge, V across the round.
 */
Surface Band(const Curve& segment, const Curve& section, Point a, Point b) {
    const auto&        basis = segment.Space();
    const auto         knots = basis.Knots();
    const auto         range = basis.Range();
    std::vector<Point> origins;
    origins.reserve(basis.Count());
    // Linear precision of the clamped basis puts the spine exactly at the Greville locations.
    for (std::size_t i = 0; i < basis.Count(); ++i) {
        const auto first = knots.begin() + i + 1;
        const auto t     = std::accumulate(first, first + basis.Degree(), 0.) / basis.Degree();
        origins.push_back(a + ((t - range.x) / (range.y - range.x)) * (b - a));
    }
    origins.front() = a;
    origins.back()  = b;
    std::vector<glm::dvec4> poles;
    poles.reserve(basis.Count() * section.Controls().size());
    for (const auto& pole : section.Controls()) {
        for (std::size_t i = 0; i < basis.Count(); ++i) {
            const auto r = segment.Controls()[i].x;
            if (!(r >= 0. && segment.Controls()[i].w == 1.)) {
                return {};
            }
            poles.emplace_back(origins[i] + r * Point(pole), 1.);
        }
    }
    return Surface::Nurbs(Tensor{
        {basis, section.Space()},
        std::move(poles)
    });
}

/**
 * @brief One staged reconstruction. The input shell is never edited in place.
 */
class VariableBuilder {
public:

    /**
     * @brief Borrows the source while owning all candidate vertices, faces and curves.
     * @param shell Inspected planar stock.
     */
    explicit VariableBuilder(const Boundary& shell)
        : shell_(shell), points_(shell.vertices_), contacts_(points_.size(), Pair(kNone)) {
    }

    /**
     * @brief Validates a common frame, distributes the profile, and closes the clipped planes.
     * @param path Directed uses in order.
     * @param law Radius law over the full path.
     * @param fit Rail and parameterization policy.
     * @return Rebuilt shell on success.
     */
    Body Build(std::span<const unsigned> path, const RadiusSpline& law, VariableFit fit) {
        const auto first = path.front();
        start_           = Vertex(first);
        end_             = Vertex(Twin(path.back()));
        axis_            = glm::normalize(points_[end_] - points_[start_]);
        left_            = Outward(first);
        right_           = Outward(Twin(first));
        const auto dot   = glm::dot(left_, right_);
        const auto turn  = glm::dot(glm::cross(left_, right_), axis_);
        if (!(turn > 1.e-3 && dot > -1. && dot < 1.)) {
            return {};
        }

        const bool          sequence = path.size() > 1 && fit != VariableFit::ANALYTIC;
        VariableSections    sections;
        std::vector<double> lengths;
        lengths.reserve(path.size());
        double total = 0.;
        for (auto h : path) {
            const auto delta = points_[Vertex(Twin(h))] - points_[Vertex(h)];
            const auto left = Outward(h), right = Outward(Twin(h));
            if (!(glm::length(glm::normalize(delta) - axis_) <= kAngular &&
                  glm::length(left - left_) <= kAngular &&
                  glm::length(right - right_) <= kAngular) ||
                (sequence && !sections.Include(left, right))) {
                return {};
            }
            lengths.push_back(glm::length(delta));
            total += lengths.back();
        }

        // Reuse the length buffer for both passes and keep the original summation order.
        double previous = 0.;
        for (std::size_t i = 0; i < lengths.size(); ++i) {
            const auto end = i + 1 == lengths.size() ? 1. : previous + lengths[i] / total;
            if (!(previous < end)) {
                return {};
            }
            lengths[i] = end;
            previous   = end;
        }

        const auto center  = -(left_ + right_) / (1. + dot);
        auto       section = sequence ? sections.Contact(center, left_, right_)
                                      : VariableArc(
                                      center,
                                      left_,
                                      glm::cross(axis_, left_),
                                      std::acos(dot) * 180. / std::numbers::pi,
                                      1.);
        if (!section) {
            return {};
        }
        BandTraces prepared;
        if (fit == VariableFit::CONTACT_SECTIONS) {
            fit = VariableFit::BIDIRECTIONAL_CAPS;
            if (sequence && dot == 0. &&
                !Prepare(path, lengths, law.Profile(), sections, *section, prepared)) {
                return {};
            }
        }
        points_.reserve(points_.size() + path.size() + 1);
        faces_.reserve(shell_.faces_.size() + path.size());
        curves_.reserve(3 * path.size() + 1);
        std::vector<std::size_t> rails;
        if (fit != VariableFit::ANALYTIC && path.size() > 1) {
            rails.reserve(path.size());
        }
        double low = 0.;
        for (std::size_t i = 0; i < path.size(); ++i) {
            const auto high = lengths[i];
            if (!(low < high) || WorkScope::Cancelled()) {
                return {};
            }
            const auto&      profile = law.Profile();
            const glm::dvec2 range{low, high};
            if (path.size() > 1 && fit == VariableFit::ANALYTIC) {
                const auto segment = profile.Segment(low, high);
                if (!segment || !Append(path[i], *segment, *section, fit, range)) {
                    return {};
                }
            } else {
                const auto trace = i < prepared.size()
                                       ? std::span<const VariableStation>(prepared[i])
                                       : std::span<const VariableStation>{};
                if (!Append(path[i], profile, *section, fit, range, trace)) {
                    return {};
                }
                if (path.size() > 1) {
                    rails.push_back(curves_.size() - 2);
                }
            }
            low = high;
        }
        prepared.clear();
        if (!Clip() || WorkScope::Cancelled()) {
            return {};
        }
        auto result = Body::FromPatches(points_, faces_, curves_);
        /*
         * Tighten broad projection hulls only on the private candidate. Section
         * curves can be absent at collapsed ends, so record each rail pair.
         */
        if (fit != VariableFit::ANALYTIC && result.Status() == BodyStatus::INTERSECTION) {
            for (std::size_t i = 0; i < path.size(); ++i) {
                const auto pair = rails.empty() ? curves_.size() - 2 : rails[i];
                if (!RefineBand(faces_[i].surface_, pair)) {
                    return result;
                }
            }
            return Body::FromPatches(points_, faces_, curves_);
        }
        return result;
    }

private:

    /**
     * @brief Tightens long cubic control hulls without changing the parameterization or geometry.
     * @param band Surface to refine in the private candidate.
     * @param pair Offset of the band's two shared contact curves.
     * @return True if the band and its two boundary curves were all refined successfully.
     */
    bool RefineBand(Surface& band, std::size_t pair) {
        const auto  sourceBand = band;
        const auto& basis      = band.ControlNet()->basis_[0];
        const auto  range      = basis.Range();
        const auto  minimum    = .05 * (range.y - range.x);
        for (unsigned level = 0; level < 3; ++level) {
            const auto source = band;
            const auto knots  = source.ControlNet()->basis_[0].Knots();
            for (std::size_t i = 1; i < knots.size(); ++i) {
                if (knots[i] - knots[i - 1] < minimum) {
                    continue;
                }
                const auto middle = .5 * (knots[i] + knots[i - 1]);
                for (unsigned k = 0; k < 3; ++k) {
                    if (WorkScope::Cancelled()) {
                        return false;
                    }
                    band = band.Insert(0, middle);
                    if (!band) {
                        return false;
                    }
                }
            }
        }
        if (const auto* chart = VariableChart::Find(sourceBand)) {
            band = chart->Bind(band);
            if (!band) {
                return false;
            }
        }
        for (unsigned i = 0; i < 2; ++i) {
            auto rail = band.IsoCurveChecked(1, double(i));
            if (!rail) {
                return false;
            }
            curves_[pair + i].curve_ = std::move(*rail);
        }
        return true;
    }

    /**
     * @brief Reads the use's original start vertex.
     * @param h Oriented use.
     * @return Source vertex.
     */
    unsigned Vertex(unsigned h) const {
        return shell_.uses_[h].vertex_;
    }

    /**
     * @brief Gets the opposite use.
     * @param h Oriented use.
     * @return Twin index.
     */
    unsigned Twin(unsigned h) const {
        return shell_.uses_[h].twin_;
    }

    /**
     * @brief Looks up a support normal.
     * @param h Original directed use.
     * @return Outward normal.
     */
    Point Outward(unsigned h) const {
        return Normal(shell_.faces_[shell_.loops_[shell_.uses_[h].loop_].face_]);
    }

    /**
     * @brief Adds the common section once, with a single vertex at a vanishing radius.
     * @param vertex Source spine station.
     * @param band Current tensor support.
     * @param t Native U at the station.
     * @param fit Whether to intersect the two terminal sections with their cap planes.
     * @param chart Optional physical support for the initial terminal drop.
     * @return True if the section is shared or was added.
     */
    bool
    Contact(unsigned vertex, const Surface& band, double t, VariableFit fit, VariableChart* chart) {
        auto& ids = contacts_[vertex];
        if (ids.x != kNone) {
            return true;
        }
        auto arc = band.IsoCurveChecked(0, t);
        if (!arc) {
            return false;
        }
        const auto a = Point(arc->Controls().front()), b = Point(arc->Controls().back());
        ids = Pair(vertex);
        if (a == b) {
            return a == points_[vertex] && (vertex == start_ || vertex == end_);
        }
        if ((fit == VariableFit::TRACED_CAPS || fit == VariableFit::PROJECTED_CAPS) &&
            (vertex == start_ || vertex == end_)) {
            auto trace = VariableCap(band, *arc, points_[vertex], vertex == end_);
            if (!trace || (chart && !chart->Include(trace->edge_, vertex == end_))) {
                return false;
            }
            arc = vertex == end_ ? trace->edge_.ReversedChecked() : std::move(trace->edge_);
            if (!arc) {
                return false;
            }
        }
        ids.y           = static_cast<unsigned>(points_.size());
        points_[vertex] = a;
        points_.push_back(b);
        curves_.push_back({ids, std::move(*arc)});
        return true;
    }

    /**
     * @brief Projects the support loop onto the contact direction in radius units.
     * @param seed Directed spine use in the support loop.
     * @param offset Contact displacement at unit radius.
     * @return Extent of the supporting planar chart normal to the edge.
     */
    double Width(unsigned seed, Point offset) const {
        const auto first = shell_.vertices_[Vertex(seed)];
        const auto scale = glm::dot(offset, offset);
        double     width = 0.;
        auto       h     = seed;
        do {
            const auto delta = shell_.vertices_[Vertex(h)] - first;
            width            = std::max(width, glm::dot(delta, offset) / scale);
            h                = shell_.uses_[h].next_;
        } while (h != seed);
        return width;
    }

    /**
     * @brief Measures transverse requirements once per orthogonal support pair.
     * @param path Directed uses in chain order.
     * @param ends Cumulative law parameters.
     * @param law Radius profile over the entire chain.
     * @param base Common section family from the planar normals.
     * @param section Shared unit arc, replaced only for compatible wider sections.
     * @param prepared Solved prefixes reused by the band fitting pass.
     * @return True when each examined band has a valid frame.
     */
    bool Prepare(
        std::span<const unsigned> path,
        std::span<const double>   ends,
        const Curve&              law,
        const VariableSections&   base,
        Curve&                    section,
        BandTraces&               prepared) const {
        const auto       center = -(left_ + right_);
        VariableSections common;
        bool             uniform = true;
        prepared.reserve(std::min<std::size_t>(path.size(), 2));
        for (std::size_t i = 0; i < path.size(); ++i) {
            if (WorkScope::Cancelled()) {
                return false;
            }
            const auto h     = path[i];
            const auto width = std::min(Width(h, center + left_), Width(Twin(h), center + right_));
            const glm::dvec2 range{i ? ends[i - 1] : 0., ends[i]};
            auto&            trace    = prepared.emplace_back(TraceVariableBand(
                law,
                section,
                shell_.vertices_[Vertex(h)],
                shell_.vertices_[Vertex(Twin(h))],
                glm::dot(center, center),
                width,
                true,
                range,
                true,
                true));
            auto             measured = base;
            if (!measured.IncludeContacts(trace)) {
                return false;
            }
            // Retry only a lower extension projected to the start radius.
            // Reaching the same chart bound with a different contact must
            // preserve the interior through-point parameter correction.
            if (!i && !trace.empty() &&
                trace.front().point_.x ==
                    -.5 * glm::length(
                              shell_.vertices_[Vertex(Twin(h))] - shell_.vertices_[Vertex(h)])) {
                const auto start = law.Point(range.x);
                if (!start) {
                    return false;
                }
                if (trace.front().point_.y == start->x) {
                    trace.clear();
                }
            }
            // Later supports still need their own endpoint solves even when
            // the chain no longer qualifies for a wider common section.
            uniform = uniform && !measured.Compatible(base) && (!i || measured.Compatible(common));
            common  = measured;
        }
        if (!uniform) {
            return true;
        }
        auto enlarged = common.Contact(center, left_, right_);
        if (!enlarged) {
            return false;
        }
        section = std::move(*enlarged);
        return true;
    }

    /**
     * @brief Attaches both rails and opposite transverse sections to the same support.
     * @param h Source directed edge.
     * @param segment Full radius law for tracing, restricted law for analytic bands.
     * @param section Unit circular section.
     * @param fit Rail and parameterization policy.
     * @param range Physical edge's interval in the full law.
     * @param trace Optional stations from the section selection pass.
     * @return True if every shared curve and loop is present.
     */
    bool Append(
        unsigned                         h,
        const Curve&                     segment,
        const Curve&                     section,
        VariableFit                      fit,
        glm::dvec2                       range,
        std::span<const VariableStation> trace = {}) {
        const bool cumulative = fit == VariableFit::BIDIRECTIONAL_CAPS;
        if (cumulative) {
            fit = VariableFit::PROJECTED_CAPS;
        }
        const auto    from = Vertex(h), to = Vertex(Twin(h));
        const auto    start = shell_.vertices_[from], end = shell_.vertices_[to];
        VariableChart chart;
        auto*         projection =
            fit == VariableFit::PROJECTED_CAPS && (from == start_ || to == end_) ? &chart : nullptr;
        Surface band;
        if (fit == VariableFit::ANALYTIC) {
            band = Band(segment, section, start, end);
        } else if (!trace.empty()) {
            band = FitVariableBand(trace, section, start, end, range, projection);
        } else {
            const auto center = -(left_ + right_) / (1. + glm::dot(left_, right_));
            const auto width  = std::min(Width(h, center + left_), Width(Twin(h), center + right_));
            band              = VariableBand(
                segment,
                section,
                start,
                end,
                glm::dot(center, center),
                width,
                fit == VariableFit::NORMALIZED || fit == VariableFit::TRACED_CAPS ||
                    fit == VariableFit::PROJECTED_CAPS,
                range,
                projection,
                cumulative);
        }
        if (!band || !Contact(from, band, range.x, fit, projection) ||
            !Contact(to, band, range.y, fit, projection)) {
            return false;
        }
        const auto a = contacts_[from], b = contacts_[to];
        for (unsigned side = 0; side < 2; ++side) {
            auto rail = band.IsoCurveChecked(1, double(side));
            if (!rail) {
                return false;
            }
            curves_.push_back({
                {a[side], b[side]},
                std::move(*rail)
            });
        }
        auto& face    = faces_.emplace_back();
        face.surface_ = std::move(band);
        if (fit == VariableFit::PROJECTED_CAPS &&
            ((from == start_ && a.x != a.y) || (to == end_ && b.x != b.y))) {
            if (!chart.Shrink()) {
                return false;
            }
            face.surface_ = chart.Bind(face.surface_);
            if (!face.surface_) {
                return false;
            }
        }
        face.reversed_ = true;
        face.outer_    = {a.x};
        if (a.x != a.y) {
            face.outer_.push_back(a.y);
        }
        face.outer_.push_back(b.y);
        if (b.x != b.y) {
            face.outer_.push_back(b.x);
        }
        return true;
    }

    /**
     * @brief Determines which rail contacts replace one oriented corner on a source face.
     * @param h Directed use.
     * @return Incoming and outgoing contact IDs, or a missing pair on an unsupported cap.
     */
    Pair Corner(unsigned h) const {
        const auto v   = Vertex(h);
        const auto ids = contacts_[v];
        if (ids.x == kNone) {
            return Pair(v);
        }
        const auto normal = Outward(h);
        if (glm::length(normal - left_) <= kAngular) {
            return Pair(ids.x);
        }
        if (glm::length(normal - right_) <= kAngular) {
            return Pair(ids.y);
        }
        if (v == start_ && glm::length(normal + axis_) <= kAngular) {
            return {ids.y, ids.x};
        }
        if (v == end_ && glm::length(normal - axis_) <= kAngular) {
            return ids;
        }
        return Pair(kNone);
    }

    /**
     * @brief Tests the untrimmed portion of a neighboring edge against its original direction.
     * @param h Original directed edge.
     * @param from Beginning of the shortened segment.
     * @param to End of the shortened segment.
     * @return True for an incident rail or a positive collinear remainder.
     */
    bool Preserved(unsigned h, unsigned from, unsigned to) const {
        const auto v = Vertex(h), w = Vertex(Twin(h));
        if (contacts_[v].x != kNone && contacts_[w].x != kNone) {
            return true;
        }
        const auto original  = shell_.vertices_[w] - shell_.vertices_[v];
        const auto remaining = points_[to] - points_[from];
        return glm::dot(remaining, original) > 0. && glm::length(glm::cross(original, remaining)) <=
                                                         kAngular * glm::dot(original, original);
    }

    /**
     * @brief Tests whether a joint lies on an artificial coplanar support split.
     * @param h Directed edge going away from an interior joint.
     * @return True only for a simple exterior seam between coplanar faces.
     */
    bool Seam(unsigned h) const {
        const auto v = Vertex(h), w = Vertex(Twin(h));
        if (v == start_ || v == end_ || contacts_[v].x == kNone || contacts_[w].x != kNone) {
            return false;
        }
        for (auto i : {h, Twin(h)}) {
            const auto face = shell_.loops_[shell_.uses_[i].loop_].face_;
            if (shell_.faces_[face].size_ != 1) {
                return false;
            }
        }
        return glm::length(Outward(h) - Outward(Twin(h))) <= kAngular;
    }

    /**
     * @brief Marks only unneeded straight vertices across dissolved planar seams.
     * @param removed Suppressed original uses.
     * @param drop Far ends of the candidate seams.
     */
    void KeepCorners(const std::vector<bool>& removed, std::vector<bool>& drop) const {
        std::vector<unsigned> first(drop.size(), kNone), count(drop.size());
        for (unsigned i = 0; i < removed.size(); ++i) {
            const auto v = Vertex(i);
            if (removed[i] || !drop[v]) {
                continue;
            }
            ++count[v];
            const auto w = Vertex(Twin(i));
            if (first[v] == kNone) {
                first[v] = w;
            } else {
                const auto a = glm::normalize(points_[v] - points_[first[v]]);
                const auto b = glm::normalize(points_[w] - points_[v]);
                drop[v]      = glm::length(a - b) <= kAngular;
            }
        }
        for (unsigned i = 0; i < drop.size(); ++i) {
            drop[i] = drop[i] && count[i] == 2;
        }
    }

    /**
     * @brief Compacts omitted planar corners while preserving the shared rail IDs.
     * @param drop Original vertex IDs to omit.
     */
    void Compact(const std::vector<bool>& drop) {
        std::vector<unsigned> remap(points_.size(), kNone);
        unsigned              next = 0;
        for (unsigned i = 0; i < points_.size(); ++i) {
            if (i >= drop.size() || !drop[i]) {
                remap[i]        = next;
                points_[next++] = points_[i];
            }
        }
        points_.resize(next);
        for (auto& edge : curves_) {
            edge.vertices_ = {remap[edge.vertices_.x], remap[edge.vertices_.y]};
        }
        for (auto& face : faces_) {
            for (auto& id : face.outer_) {
                id = remap[id];
            }
            for (auto& ring : face.holes_) {
                for (auto& id : ring) {
                    id = remap[id];
                }
            }
        }
    }

    /**
     * @brief Rebuilds clipped planar loops, crossing artificial support seams exactly once.
     * @return True for positive remnants and unambiguous planar loops.
     */
    bool Clip() {
        const auto        count = shell_.uses_.size();
        std::vector<bool> removed(count), visited(count), drop(contacts_.size());
        bool              merged = false;
        if (faces_.size() > 1) {
            for (unsigned h = 0; h < count; ++h) {
                if (Seam(h)) {
                    removed[h] = removed[Twin(h)] = true;
                    drop[Vertex(Twin(h))]         = true;
                    merged                        = true;
                }
            }
            if (merged) {
                KeepCorners(removed, drop);
            }
        }
        for (const auto& source : shell_.faces_) {
            const auto& outer = shell_.loops_[source.first_];
            auto        first = outer.first_;
            while (first < outer.first_ + outer.size_ && removed[first]) {
                ++first;
            }
            if (first == outer.first_ + outer.size_) {
                return false;
            }
            if (visited[first]) {
                continue;
            }
            auto& face    = faces_.emplace_back();
            face.surface_ = Surface::Plane(source.plane_);
            for (unsigned j = 0; j < source.size_; ++j) {
                const auto& loop = shell_.loops_[source.first_ + j];
                auto&       ring = j ? face.holes_.emplace_back() : face.outer_;
                ring.reserve(loop.size_ + 1);
                const auto seed = j ? loop.first_ : first;
                auto       h    = seed;
                do {
                    if (visited[h]) {
                        return false;
                    }
                    visited[h]      = true;
                    const auto ids  = Corner(h);
                    auto       next = shell_.uses_[h].next_;
                    while (removed[next]) {
                        if (visited[next]) {
                            return false;
                        }
                        visited[next] = true;
                        next          = shell_.uses_[Twin(next)].next_;
                    }
                    const auto target = Corner(next);
                    if (ids.x == kNone || target.x == kNone || !Preserved(h, ids.y, target.x)) {
                        return false;
                    }
                    if (!drop[Vertex(h)]) {
                        ring.push_back(ids.x);
                        if (ids.x != ids.y) {
                            ring.push_back(ids.y);
                        }
                    }
                    h = next;
                } while (h != seed);
            }
        }
        if (merged) {
            Compact(drop);
        }
        return true;
    }

    /**
     * @brief Original solid and independent construction buffers.
     */
    const Boundary&          shell_;
    std::vector<Point>       points_;
    std::vector<Pair>        contacts_;
    std::vector<TrimmedFace> faces_;
    std::vector<CurveEdge>   curves_;

    /**
     * @brief Source terminal IDs, common tangent and ordered support normals.
     */
    unsigned start_{}, end_{};
    Point    axis_{}, left_{}, right_{};
};

}

/**
 * @brief Rejects nonplanar source records and preserves the input on every failure.
 * @param shell Source stock.
 * @param selected Physical edge indices.
 * @param start Station nearest the first terminal.
 * @param law Radius law over the chain.
 * @return Verified candidate or invalid handle.
 */
Body VariableBlend(
    const Boundary&           shell,
    std::span<const unsigned> selected,
    Point                     start,
    const RadiusSpline&       law) {
    return VariableBlend(shell, selected, start, law, VariableFit::ANALYTIC);
}

Body VariableBlend(
    const Boundary&           shell,
    std::span<const unsigned> selected,
    Point                     start,
    const RadiusSpline&       law,
    VariableFit               fit) {
    if (fit != VariableFit::ANALYTIC && fit != VariableFit::PHYSICAL &&
        fit != VariableFit::NORMALIZED && fit != VariableFit::TRACED_CAPS &&
        fit != VariableFit::PROJECTED_CAPS && fit != VariableFit::BIDIRECTIONAL_CAPS &&
        fit != VariableFit::CONTACT_SECTIONS) {
        return {};
    }
    if (selected.empty() || shell.geometry_ || shell.seams_ || WorkScope::Cancelled()) {
        return {};
    }
    const auto path = Walk(shell, selected, start);
    if (path.empty()) {
        return {};
    }
    return VariableBuilder(shell).Build(path, law, fit);
}
}
