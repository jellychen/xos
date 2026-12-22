/**
 * @file edit-nets.cc
 * @brief Transactional control-net editing across connected solid faces.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "control-nets.h"
#include "edge-continuity.h"
#include "refit.h"
#include "solid/topo/patch-shell.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace XOS::TS::Solid {

namespace {
using Status = NetEditStatus;
using Row    = std::vector<glm::dvec4>;
using Axis   = std::pair<std::size_t, unsigned>;

/**
 * @brief Per-face scratch data kept separate from the immutable source.
 */
struct Picked {
    /**
     * @brief Original support, planned axes and local fit.
     */
    const Tensor*         source_;
    std::array<Basis, 2>  target_;
    std::optional<Tensor> fit_;

    /**
     * @brief Fixed directions and adjacency of the two axes.
     */
    std::array<bool, 2>                               held_{};
    std::array<std::vector<std::pair<Axis, bool>>, 2> links_;

    /**
     * @brief Verified replacement support and its report.
     */
    Surface    surface_;
    FaceEdited report_;
};

using Picks = std::map<std::size_t, Picked>;

/**
 * @brief Creates a refusal without leaking any partially constructed snapshot.
 * @param status Failure category.
 * @param face Affected face if known.
 * @param edge Affected edge if known.
 * @return Empty transaction with the supplied diagnostic.
 */
NetEdited
Refuse(Status status, std::optional<std::size_t> face = {}, std::optional<std::size_t> edge = {}) {
    NetEdited result;
    result.status_ = status;
    result.face_   = face;
    result.edge_   = edge;
    return result;
}

/**
 * @brief Maps a half-edge to the owning face.
 * @param shell Original boundary.
 * @param use Half-edge index.
 * @return Face index in the snapshot.
 */
std::size_t Owner(const Boundary& shell, unsigned use) {
    return shell.loops_[shell.uses_[use].loop_].face_;
}

/**
 * @brief Matches the increasing edge curve to the local tensor direction.
 * @param shell Original boundary.
 * @param use Half-edge index.
 * @return True for coincident increasing directions.
 */
bool Rising(const Boundary& shell, unsigned use) {
    const auto& g    = *shell.geometry_;
    const auto  side = g.sides_[use];
    return ((side == 0 || side == 3) != bool(g.reversed_[Owner(shell, use)])) ==
           (shell.edges_[shell.uses_[use].edge_].x == use);
}

/**
 * @brief Locates a boundary pole in tensor storage.
 * @param net Fitted net.
 * @param side Native side.
 * @param i Increasing coordinate along the side.
 * @return Mutable homogeneous control.
 */
glm::dvec4& Pole(Tensor& net, unsigned side, std::size_t i) {
    const auto d     = side / 2;
    const auto fixed = (net.basis_[1 - d].Count() - 1) * (side % 2);
    return net.controls_[(d ? fixed : i) + net.basis_[0].Count() * (d ? i : fixed)];
}

/**
 * @brief Transfers a knot layout onto another domain without rounding the endpoints.
 * @param from Leading basis.
 * @param to Receiving basis.
 * @param reversed Whether the edge direction changes.
 * @return Placed knots or no value on parameter collapse.
 */
std::optional<Basis> MapBasis(const Basis& from, const Basis& to, bool reversed) {
    const auto r = from.Range(), s = to.Range();
    if (!reversed && r == s) {
        return from;
    }
    std::vector<double> knots(from.Knots().begin(), from.Knots().end());
    if (reversed) {
        std::reverse(knots.begin(), knots.end());
    }
    for (auto& t : knots) {
        if (t == r.x) {
            t = reversed ? s.y : s.x;
        } else if (t == r.y) {
            t = reversed ? s.x : s.y;
        } else {
            t = s.x + (s.y - s.x) * ((reversed ? r.y - t : t - r.x) / (r.y - r.x));
        }
    }
    return Basis::Adopt(to.Degree(), std::move(knots));
}

/**
 * @brief Propagates one knot vector through each connected group of axes.
 * @param picks Staged faces in record order.
 * @return False when a shared layout conflicts with a fixed row.
 */
bool ShareKnots(Picks& picks) {
    std::map<Axis, bool> directions;
    std::vector<Axis>    group;
    for (auto& [f, p] : picks) {
        for (unsigned d = 0; d < 2; ++d) {
            if (p.links_[d].empty() || !directions.emplace(Axis{f, d}, false).second) {
                continue;
            }
            group.assign(1, Axis{f, d});
            bool odd = false;
            for (std::size_t i = 0; i < group.size(); ++i) {
                const auto [face, axis] = group[i];
                const auto way          = directions.at(group[i]);
                for (const auto& [next, reverse] : picks.at(face).links_[axis]) {
                    auto [it, inserted] = directions.emplace(next, way != reverse);
                    if (inserted) {
                        group.push_back(next);
                    } else if (it->second != (way != reverse)) {
                        odd = true;
                    }
                }
            }
            const auto  fixed = [&](Axis a) { return picks.at(a.first).held_[a.second]; };
            const auto  it    = std::find_if(group.begin(), group.end(), fixed);
            const auto  lead  = it == group.end() ? group.front() : *it;
            const auto& basis = picks.at(lead.first).target_[lead.second];
            if (odd) {
                const auto back = MapBasis(basis, basis, true);
                if (!back || !std::ranges::equal(back->Knots(), basis.Knots())) {
                    return false;
                }
            }
            for (const auto& member : group) {
                if (member == lead) {
                    continue;
                }
                auto& target = picks.at(member.first).target_[member.second];
                auto placed = MapBasis(basis, target, directions.at(lead) != directions.at(member));
                if (!placed ||
                    (fixed(member) && !std::ranges::equal(placed->Knots(), target.Knots()))) {
                    return false;
                }
                target = std::move(*placed);
            }
        }
    }
    return true;
}

/**
 * @brief Validates the request before allocating any sample arrays.
 * @param edits Face selections in caller order.
 * @param limits Deviation and continuity constraints.
 * @return Refusal or no value.
 */
std::optional<NetEdited> Validate(std::span<const FaceEdit> edits, EditLimits limits) {
    if (edits.empty() || !(limits.tolerance_ > 0. && std::isfinite(limits.tolerance_)) ||
        (limits.continuity_ != NetContinuity::KEEP && limits.continuity_ != NetContinuity::G0)) {
        return Refuse(Status::ARGUMENT);
    }
    std::set<std::size_t> seen;
    std::size_t           total = 0;
    for (const auto& edit : edits) {
        if (!seen.insert(edit.face_).second) {
            return Refuse(Status::ARGUMENT, edit.face_);
        }
        std::size_t count = 1;
        for (unsigned d = 0; d < 2; ++d) {
            const auto degree = edit.degree_[d];
            if (!degree || degree > Basis::MaxDegree() || !edit.spans_[d] ||
                edit.spans_[d] > 4096 - degree) {
                return Refuse(Status::ARGUMENT, edit.face_);
            }
            count *= 4 * (degree + edit.spans_[d]) + 1;
        }
        total += count;
        if (count > Detail::kRefitSamples || total > Detail::kEditSamples) {
            auto failure     = Refuse(Status::TOO_MANY_SAMPLES, edit.face_);
            failure.samples_ = count > Detail::kRefitSamples ? count : total;
            return failure;
        }
    }
    return {};
}

using Edges = std::map<std::size_t, glm::uvec2>;
using Held  = std::map<std::size_t, Row>;

/**
 * @brief Pairs selected uses and pins representable exterior boundaries.
 * @param shell Validated input boundary.
 * @param picks Selected faces and requested layouts.
 * @param edges Ordered uses with selected lower face first.
 * @param held Exact boundary rows indexed by edge.
 * @return Refusal or no value.
 */
std::optional<NetEdited> Plan(const Boundary& shell, Picks& picks, Edges& edges, Held& held) {
    const auto& g = *shell.geometry_;
    for (auto& [f, p] : picks) {
        const auto&         loop = shell.loops_[shell.faces_[f].first_];
        std::array<bool, 4> seen{};
        for (unsigned i = loop.first_; i < loop.first_ + loop.size_; ++i) {
            const auto e    = shell.uses_[i].edge_;
            const auto side = g.sides_[i];
            if (side >= 4 || seen[side]) {
                return Refuse(Status::SIDE_SPLIT, f, e);
            }
            seen[side]       = true;
            const auto pair  = shell.edges_[e];
            const auto other = i == pair.x ? pair.y : pair.x;
            if (!edges.emplace(e, glm::uvec2{i, other}).second) {
                continue;
            }
            const auto     n = Owner(shell, other);
            const unsigned d = side / 2;
            if (!picks.contains(n)) {
                auto basis = p.target_[d];
                if (auto row = Detail::HeldBoundary(*p.source_, side, basis)) {
                    if (p.held_[d] && !std::ranges::equal(p.target_[d].Knots(), basis.Knots())) {
                        return Refuse(Status::CORNER_HELD, f, e);
                    }
                    p.held_[d]   = true;
                    p.target_[d] = std::move(basis);
                    held.emplace(e, std::move(*row));
                }
                continue;
            }
            auto&          q = picks.at(n);
            const unsigned k = g.sides_[other] / 2;
            if (k >= 2 || p.target_[d].Degree() != q.target_[k].Degree() ||
                p.target_[d].Count() != q.target_[k].Count()) {
                return Refuse(Status::SPANS_DIFFER, f, e);
            }
            const bool reversed = Rising(shell, i) != Rising(shell, other);
            p.links_[d].emplace_back(Axis{n, k}, reversed);
            q.links_[k].emplace_back(Axis{f, d}, reversed);
        }
    }
    if (!ShareKnots(picks)) {
        return Refuse(Status::SPANS_DIFFER);
    }
    return {};
}

/**
 * @brief Checks the complete partition budget before running the fits.
 * @param picks Faces and final knot layouts.
 * @return Refusal or no value.
 */
std::optional<NetEdited> Fit(Picks& picks) {
    std::size_t total = 0;
    for (const auto& [f, p] : picks) {
        for (const auto& axis : p.target_) {
            const auto knots = axis.Knots();
            for (auto i = axis.Degree(); i < axis.Count(); ++i) {
                if (knots[i + 1] - knots[i] < 1.2e-8) {
                    return Refuse(Status::ARGUMENT, f);
                }
            }
        }
        const auto count = Detail::CertificateSize(*p.source_, p.target_);
        total += count;
        if (!count || count > Detail::kRefitSamples || total > Detail::kEditSamples) {
            auto error     = Refuse(Status::TOO_MANY_SAMPLES, f);
            error.samples_ = count > Detail::kRefitSamples ? count : total;
            return error;
        }
    }
    for (auto& [f, p] : picks) {
        auto uniform = p.target_;
        for (auto& axis : uniform) {
            auto space =
                Detail::RefitSpace(axis.Range(), axis.Degree(), axis.Count() - axis.Degree());
            if (!space) {
                return Refuse(Status::ARGUMENT, f);
            }
            axis = std::move(*space);
        }
        p.fit_ = Detail::RefitNet(*p.source_, std::move(uniform));
        if (!p.fit_) {
            return Refuse(Status::FAILED, f);
        }
        p.fit_->basis_ = std::move(p.target_);
    }
    return {};
}

/**
 * @brief Pins fixed rows, agrees on corner controls and copies each shared row once.
 * @param shell Source incidence and parameter directions.
 * @param picks Fitted nets.
 * @param edges Affected edges in record order.
 * @param held Unchanged exterior rows.
 * @param curves Replacement curves oriented from the canonical first use.
 * @return Refusal or no value.
 */
std::optional<NetEdited> Stitch(
    const Boundary&               shell,
    Picks&                        picks,
    const Edges&                  edges,
    const Held&                   held,
    std::map<std::size_t, Curve>& curves) {
    const auto&                    sides = shell.geometry_->sides_;
    std::map<unsigned, glm::dvec4> corners;
    for (const auto& [e, row] : held) {
        const auto use    = edges.at(e).x;
        const auto f      = Owner(shell, use);
        auto&      net    = *picks.at(f).fit_;
        const auto pair   = shell.edges_[e];
        const bool rising = Rising(shell, use);
        for (unsigned j = 0; j < 2; ++j) {
            const auto& point      = (rising != bool(j)) ? row.front() : row.back();
            const auto [it, added] = corners.emplace(shell.uses_[pair[j]].vertex_, point);
            if (!added && it->second != point) {
                return Refuse(Status::CORNER_HELD, f, e);
            }
        }
        for (std::size_t i = 0; i < row.size(); ++i) {
            Pole(net, sides[use], i) = row[i];
        }
    }
    for (auto& [f, p] : picks) {
        const auto& loop = shell.loops_[shell.faces_[f].first_];
        for (auto use = loop.first_; use < loop.first_ + loop.size_; ++use) {
            const auto& edge  = shell.uses_[use];
            const auto  side  = sides[use];
            const auto  first = Rising(shell, use) == (use == shell.edges_[edge.edge_].x);
            auto& corner = Pole(*p.fit_, side, first ? 0 : p.fit_->basis_[side / 2].Count() - 1);
            corner       = corners.try_emplace(edge.vertex_, corner).first->second;
        }
    }
    for (const auto& [e, uses] : edges) {
        if (held.contains(e)) {
            continue;
        }
        const auto  f = Owner(shell, uses.x), n = Owner(shell, uses.y);
        auto&       net  = *picks.at(f).fit_;
        const auto  side = sides[uses.x];
        const auto& axis = net.basis_[side / 2];
        Row         row(axis.Count());
        const bool  forward = Rising(shell, uses.x);
        for (std::size_t i = 0; i < row.size(); ++i) {
            row[i] = Pole(net, side, i);
        }
        if (picks.contains(n)) {
            auto&      other   = *picks.at(n).fit_;
            const auto flipped = forward != Rising(shell, uses.y);
            for (std::size_t i = 0; i < row.size(); ++i) {
                Pole(other, sides[uses.y], i) = row[flipped ? row.size() - 1 - i : i];
            }
        }
        auto curve = Curve::Create(axis, row);
        if (curve && !forward) {
            curve = curve->ReversedChecked();
        }
        if (!curve) {
            return Refuse(Status::FAILED, f, e);
        }
        curves.emplace(e, std::move(*curve));
    }
    return {};
}

/**
 * @brief Certifies all modified supports before rebuilding any topology.
 * @param shell Original snapshot.
 * @param picks Staged face edits.
 * @param curves Staged edge replacements.
 * @param tolerance Maximum permitted movement.
 * @param candidate Receives the closed body on success.
 * @return Refusal or no value.
 */
std::optional<NetEdited> Assemble(
    const Boundary&                     shell,
    Picks&                              picks,
    const std::map<std::size_t, Curve>& curves,
    double                              tolerance,
    Body&                               candidate) {
    std::vector<const Surface*> replacements(shell.faces_.size());
    std::vector<const Curve*>   boundaries(shell.edges_.size());
    for (auto& [f, p] : picks) {
        const auto bound = Detail::NetDistance(*p.source_, *p.fit_);
        if (!bound) {
            return Refuse(Status::FAILED, f);
        }
        if (*bound > tolerance) {
            auto error   = Refuse(Status::PAST_TOLERANCE, f);
            error.bound_ = *bound;
            return error;
        }
        p.report_.bound_ = *bound;
        p.surface_       = Surface::Nurbs(std::move(*p.fit_));
        if (!p.surface_) {
            return Refuse(Status::FAILED, f);
        }
        replacements[f] = &p.surface_;
    }
    for (const auto& [e, c] : curves) {
        boundaries[e] = &c;
    }
    candidate = Detail::ReplayPatches(shell, replacements, boundaries);
    if (!candidate || candidate.Shell().edges_ != shell.edges_ ||
        candidate.Shell().vertices_ != shell.vertices_ ||
        candidate.Shell().geometry_->sides_ != shell.geometry_->sides_ || !candidate.Check()) {
        return Refuse(Status::FAILED);
    }
    return {};
}

/**
 * @brief Checks the continuity policy and records movement for every affected edge.
 * @param shell Source boundary.
 * @param candidate Verified new boundary.
 * @param picks Changed faces.
 * @param edges All affected edge uses.
 * @param held Unmodified boundaries.
 * @param policy Requested continuity rule.
 * @param reports Edge reports in record order.
 * @return Refusal or no value.
 */
std::optional<NetEdited> Inspect(
    const Boundary&          shell,
    const Boundary&          candidate,
    const Picks&             picks,
    const Edges&             edges,
    const Held&              held,
    NetContinuity            policy,
    std::vector<EdgeEdited>& reports) {
    reports.reserve(edges.size());
    for (const auto& [e, uses] : edges) {
        const auto f = Owner(shell, uses.x), n = Owner(shell, uses.y);
        const auto now = Detail::EdgeContinuity(candidate, e);
        if (!now || now->first < 0) {
            return Refuse(Status::FAILED, f, e);
        }
        if (policy == NetContinuity::KEEP) {
            const auto was = Detail::EdgeContinuity(shell, e);
            if (!was) {
                return Refuse(Status::FAILED, f, e);
            }
            if (now->first < was->first) {
                auto error    = Refuse(Status::CONTINUITY_LOST, f, e);
                error.orders_ = {was->first, now->first};
                error.angles_ = {was->second, now->second};
                return error;
            }
        }
        const auto kind  = held.contains(e)    ? EdgeEdit::HELD
                           : f == n            ? EdgeEdit::SEAM
                           : picks.contains(n) ? EdgeEdit::INNER
                                               : EdgeEdit::FOLLOWED;
        const auto moved = held.contains(e)
                               ? 0.
                               : std::max(
                                     picks.at(f).report_.bound_,
                                     picks.contains(n) ? picks.at(n).report_.bound_ : 0.);
        reports.push_back({e, kind, moved, now->second});
    }
    return {};
}
}

/**
 * @brief Rebuilds selected tensor faces in one transaction, preserving boundary numbering.
 * @param body Immutable input snapshot.
 * @param edits Unique face indices with requested degrees and spans.
 * @param limits Positive movement tolerance and continuity policy.
 * @return Verified body with ordered reports or a diagnostic without a candidate.
 */
NetEdited
ControlNets::EditNets(const Body& body, std::span<const FaceEdit> edits, EditLimits limits) {
    if (auto error = Validate(edits, limits)) {
        return std::move(*error);
    }
    Picks picks;
    for (const auto& edit : edits) {
        const auto f    = edit.face_;
        const auto read = FaceNet(body, f, Detail::kRefitSamples);
        if (read.rational_) {
            return Refuse(Status::RATIONAL, f);
        }
        if (!read || read.editable_ != NetStatus::SUCCESS) {
            auto error    = Refuse(Status::NET, f);
            error.reason_ = read ? read.editable_ : read.status_;
            return error;
        }
        const auto* source = body.Shell().geometry_->surfaces_[f].ControlNet();
        auto        u      = Detail::RefitSpace(read.domain_[0], edit.degree_[0], edit.spans_[0]);
        auto        v      = Detail::RefitSpace(read.domain_[1], edit.degree_[1], edit.spans_[1]);
        if (!u || !v) {
            return Refuse(Status::ARGUMENT, f);
        }
        Picked p{
            source, {std::move(*u), std::move(*v)},
             {},
             {},
             {},
             {},
             {}
        };
        p.report_ = {
            f,
            {read.degree_,                                  read.count_},
            {edit.degree_, {p.target_[0].Count(), p.target_[1].Count()}},
            0.
        };
        picks.emplace(f, std::move(p));
    }
    const auto&                  shell = body.Shell();
    Edges                        edges;
    Held                         held;
    std::map<std::size_t, Curve> curves;
    if (auto error = Plan(shell, picks, edges, held)) {
        return std::move(*error);
    }
    if (auto error = Fit(picks)) {
        return std::move(*error);
    }
    if (auto error = Stitch(shell, picks, edges, held, curves)) {
        return std::move(*error);
    }
    Body candidate;
    if (auto error = Assemble(shell, picks, curves, limits.tolerance_, candidate)) {
        return std::move(*error);
    }
    NetEdited result;
    if (auto error = Inspect(
            shell, candidate.Shell(), picks, edges, held, limits.continuity_, result.edges_)) {
        return std::move(*error);
    }
    result.faces_.reserve(edits.size());
    for (const auto& edit : edits) {
        result.faces_.push_back(picks.at(edit.face_).report_);
    }
    result.body_   = std::move(candidate);
    result.status_ = Status::SUCCESS;
    return result;
}
}
