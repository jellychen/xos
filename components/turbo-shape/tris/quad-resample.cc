/**
 * @file quad-resample.cc
 * @brief Enforces integer side lengths and shares all samples on adjacent patches.
 */

#include "quad-resample.h"
#include "quad-fit.h"
#include "quad-routing.h"

#include "base/parallel/parallel.h"
#include "soup/packed-contact.h"
#include "soup/soup.h"
#include "tessellation/quad-split.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <unordered_map>
#include <utility>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {
namespace {

/**
 * @brief Sentinel for an unassigned index.
 */
constexpr Index kMissing = std::numeric_limits<Index>::max();

/**
 * @brief Records the first directed side, its neighboring patch and the first interior sample.
 */
struct Side {
    /**
     * @brief Edge associated with this record.
     */
    Index edge_;

    /**
     * @brief Neighbor.
     */
    Index neighbor_ = kMissing;

    /**
     * @brief First.
     */
    Index first_ = kMissing;
};

/**
 * @brief Links opposite edges and adjacent patches before rounding the mean grid interval count.
 * @param patches Oriented patch domains.
 * @param field Domain vertices and per-triangle spacing.
 * @param limit Hard upper bound on the sum of patch areas in cells.
 * @param sides Shared edge records populated during the traversal.
 * @return Integer lengths per directed edge, or an empty vector for an invalid seam.
 */
std::vector<Index> Lengths(
    std::span<const Quad>               patches,
    const Field&                        field,
    size_t                              limit,
    std::unordered_map<uint64_t, Side>& sides) {
    std::vector<Index> root(2 * patches.size());
    std::iota(root.begin(), root.end(), 0u);
    auto find = [&](Index i) {
        while (root[i] != i) {
            root[i] = root[root[i]];
            i       = root[i];
        }

        return i;
    };
    std::vector<double> lengths(root.size());
    std::vector<double> scales(field.points_.size());
    std::vector<int>    samples(scales.size());
    for (Index i = 0; i < field.corners_.size(); ++i) {
        scales[field.corners_[i]] += field.spacing_[i / 3];
        ++samples[field.corners_[i]];
    }
    const double average =
        std::accumulate(field.spacing_.begin(), field.spacing_.end(), 0.) / field.spacing_.size();
    for (Index i = 0; i < scales.size(); ++i) {
        scales[i] = samples[i] ? scales[i] / samples[i] : average;
    }

    for (Index f = 0; f < patches.size(); ++f) {
        const auto& q = patches[f];
        for (Index j = 0; j < 4; ++j) {
            const auto a = q[j], b = q[(j + 1) % 4], group = 2 * f + j % 2;
            const auto [it, first] = sides.try_emplace(Key(a, b), Side{4 * f + j});
            if (!first) {
                auto&      side = it->second;
                const auto e    = side.edge_;
                if (side.neighbor_ != kMissing || patches[e / 4][e % 4] != b) {
                    return {};
                }
                side.neighbor_ = f;
                const auto u = find(group), v = find(2 * (e / 4) + e % 2);
                root[std::max(u, v)] = std::min(u, v);
            }
            lengths[group] +=
                glm::length(field.points_[a] - field.points_[b]) / (scales[a] + scales[b]);
        }
    }

    /*
     * Every track has a single integer variable. Averaging the continuous side
     * lengths before rounding minimizes squared disagreement within the track.
     */
    std::vector<Index> counts(root.size(), 1);
    for (Index i = 0; i < root.size(); ++i) {
        const auto parent = find(i);
        if (parent != i) {
            lengths[parent] += lengths[i];
            ++counts[parent];
        }
    }

    for (Index i = 0; i < root.size(); ++i) {
        if (root[i] == i) {
            lengths[i] /= counts[i];
            if (!std::isfinite(lengths[i])) {
                return {};
            }
        }
    }

    /*
     * A track can wind through many patches. Round its multiplicity only
     * once, then charge the products of the two tracks at every crossing.
     * Bisection changes the common scale without ever breaking a seam.
     */
    const auto assign = [&](double factor) {
        for (Index i = 0; i < root.size(); ++i) {
            const double n = std::round(lengths[root[i]] * factor);
            counts[i]      = Index(std::clamp(n, 1., double(limit) + 1));
        }
        size_t cells = 0;
        for (size_t i = 0; i < counts.size(); i += 2) {
            const auto area = uint64_t(counts[i]) * counts[i + 1];
            if (area > limit - cells) {
                return false;
            }
            cells += area;
        }
        return true;
    };
    if (!assign(1.)) {
        double lo = 0, hi = 1;
        for (unsigned pass = 0; pass < 28; ++pass) {
            const double mid = std::midpoint(lo, hi);
            if (assign(mid)) {
                lo = mid;
            } else {
                hi = mid;
            }
        }
        if (!assign(lo)) {
            return {};
        }
    }
    return counts;
}

/**
 * @brief Relaxes free grid nodes and backtracks projections that would fold a cell.
 * @param source Original surface for nearest point queries.
 * @param points Grid vertices updated in place.
 * @param cells Grid connectivity.
 * @param fixed Feature and boundary constraints.
 * @param reduced Allow additional smoothing for a heavily decimated scan.
 * @return Whether all final cells remain valid at float precision.
 */
bool Relax(
    const TriangleProjector&       source,
    std::vector<Vec>&              points,
    std::span<const Quad>          cells,
    std::span<const unsigned char> fixed,
    bool                           reduced) {
    std::vector<Vec> normals;
    normals.reserve(cells.size());
    std::vector<double> floor;
    floor.reserve(cells.size());
    std::vector<int> degree(points.size());
    for (const auto& q : cells) {
        normals.push_back(CellNormal(points, q));
        const auto bound = CornerBound(points, q, normals.back());
        if (!bound) {
            return false;
        }

        floor.push_back(std::min(.25, .98 * bound));
        for (auto id : q) {
            degree[id] += 2;
        }
    }
    /*
     * The length of the mean unit normal drops at creases and poles.
     * Reduce tangential drift there. Leave already orthogonal bends in
     * place so that projection onto a faceted arc does not shrink it.
     */
    std::vector<Vec>    proposal(points.size(), Vec(0));
    std::vector<double> step(points.size(), 1.);
    for (size_t f = 0; f < cells.size(); ++f) {
        const auto& q = cells[f];
        for (int j = 0; j < 4; ++j) {
            const auto v = q[j];
            const Vec  a = points[q[(j + 1) % 4]] - points[v],
                      b  = points[q[(j + 3) % 4]] - points[v];
            const double sine =
                glm::dot(normals[f], glm::cross(a, b)) / std::sqrt(glm::dot(a, a) * glm::dot(b, b));
            step[v] = std::min(step[v], sine);
            proposal[v] += normals[f];
        }
    }
    for (size_t i = 0; i < points.size(); ++i) {
        const double bend = std::max(0., 1. - 2 * glm::length(proposal[i]) / degree[i]);
        const double skew = std::clamp((1. - step[i]) * 15., 0., 1.);
        step[i]           = .45 * (1. + 50. * bend * skew) / (1. + 300. * bend);
    }
    const int passes = reduced ? 12 : 6;
    for (int pass = 0; pass < passes; ++pass) {
        std::fill(proposal.begin(), proposal.end(), Vec(0));
        for (const auto& q : cells) {
            for (int j = 0; j < 4; ++j) {
                proposal[q[j]] += points[q[(j + 1) % 4]] + points[q[(j + 3) % 4]];
            }
        }

        Base::ParallelFor(points.size(), 512, [&](size_t i) {
            if (fixed[i]) {
                proposal[i] = points[i];
                return;
            }
            const auto target = pass ? glm::mix(
                                           points[i],
                                           proposal[i] / double(degree[i]),
                                           reduced ? std::min(.65, step[i] * 1.6) : step[i])
                                     : points[i];
            proposal[i]       = source.Project(target);
        });

        for (int retry = 0;; ++retry) {
            bool valid = true;
            for (size_t i = 0; i < cells.size(); ++i) {
                const auto& q = cells[i];
                if (CornerBound(proposal, q, normals[i]) < floor[i]) {
                    valid = false;
                    for (auto id : q) {
                        proposal[id] = retry < 5 ? 0.5 * (proposal[id] + points[id]) : points[id];
                    }
                }
            }
            if (valid) {
                break;
            }
        }
        points.swap(proposal);
    }

    return true;
}

/**
 * @brief Retracts only vertices of collapsed, reversed or intersecting projected cells.
 * @param anchor Unprojected lattice with exactly the same indexing.
 * @param points Proposed positions, modified in place.
 * @param cells Original quad rings.
 * @param output Float mesh updated after each round and subject to the final independent audit.
 * @param settling Respect the accepted corner floor when settling rotated edges.
 * @return Whether all projected cells are safe at publication precision.
 */
bool Retract(
    const std::vector<Vec>& anchor,
    std::vector<Vec>&       points,
    std::span<const Quad>   cells,
    Soup&                   output,
    bool                    settling = false) {
    auto                       vertices = output.Vertices().View();
    std::vector<unsigned char> touched(points.size()), hits(cells.size());
    /*
     * The first rounds retain some displacement. Later rounds restore
     * the entire affected patch, including neighbors newly implicated by
     * the last move. The caller still rejects any unresolved contact.
     */
    constexpr int kPartialSteps = 5, kMaxSteps = 14;
    for (int step = 0; step < kMaxSteps; ++step) {
        std::fill(touched.begin(), touched.end(), 0);
        bool valid = true;
        for (const auto& q : cells) {
            const auto   n     = CellNormal(anchor, q);
            const double floor = settling ? std::min(.064, .99 * CornerBound(anchor, q, n)) : .064;
            if (CornerBound(points, q, n) < floor ||
                CornerBound(points, q, CellNormal(points, q)) < .062) {
                valid = false;
                for (auto i : q) {
                    touched[i] = 1;
                }
            }
        }
        if (valid) {
            if (MarkQuadContacts(vertices, output.FacesIndices().View(), hits)) {
                return true;
            }
            for (size_t f = 0; f < cells.size(); ++f) {
                if (hits[f]) {
                    for (auto v : cells[f]) {
                        touched[v] = 1;
                    }
                }
            }
        }
        bool changed = false;
        for (size_t i = 0; i < points.size(); ++i) {
            if (touched[i] && points[i] != anchor[i]) {
                points[i] = step < kPartialSteps ? glm::mix(anchor[i], points[i], .48) : anchor[i];
                vertices[i] = glm::vec3(points[i]);
                changed     = true;
            }
        }
        if (!changed) {
            break;
        }
    }
    return false;
}

/**
 * @brief Reverts a fit that could not separate all displaced sheets.
 * @param anchor Last accepted coordinates.
 * @param points Candidate coordinates, synchronized with the float output on return.
 * @param cells Oriented cell rings.
 * @param output Geometry carrying the corresponding polygon indices.
 * @param settling Keep the accepted shape as the reference for corner quality.
 * @return Whether the new coordinates survived the contact check.
 */
bool AcceptFit(
    const std::vector<Vec>& anchor,
    std::vector<Vec>&       points,
    std::span<const Quad>   cells,
    Soup&                   output,
    bool                    settling = false) {
    auto vertices = output.Vertices().View();
    for (size_t i = 0; i < points.size(); ++i) {
        vertices[i] = glm::vec3(points[i]);
    }
    if (Retract(anchor, points, cells, output, settling)) {
        return true;
    }
    points = anchor;
    for (size_t i = 0; i < points.size(); ++i) {
        vertices[i] = glm::vec3(points[i]);
    }
    return false;
}

/**
 * @brief Pulls the grid toward source detail missed by projecting only grid nodes.
 * @param samples Source vertices in model space.
 * @param radius Mean half diagonal of the initial cells.
 * @param fixed Immovable feature and boundary vertices.
 * @param output Current grid at publication precision.
 * @param targets Scratch storage for barycentric displacement sums.
 * @param weights Accumulated influence of each grid vertex.
 * @return False if the current grid has no valid projection surface.
 */
bool SampleResiduals(
    std::span<const glm::vec3>     samples,
    double                         radius,
    std::span<const unsigned char> fixed,
    const Soup&                    output,
    std::vector<Vec>&              targets,
    std::vector<double>&           weights) {
    const auto         verts = output.Vertices().View();
    std::vector<Index> triangles;
    if (!EmbeddedPolygons(verts, output.FacesIndices().View(), output.FacesCount(), &triangles)) {
        return false;
    }
    AccumulateResiduals(samples, radius, fixed, verts, triangles, false, targets, weights);
    return true;
}

/**
 * @brief Fits orthogonal equal-length diagonals in each tangent plane and averages shared nodes.
 * @param samples Source vertices for the reverse projection pass.
 * @param source Spatial index for forward projection.
 * @param points Accepted initial positions, modified only for movable vertices.
 * @param cells Oriented cell rings shared by both fits.
 * @param fixed Feature and boundary locks.
 * @param output Mutable float coordinates checked before the final independent audit.
 */
void FitSquares(
    std::span<const glm::vec3>     samples,
    const TriangleProjector&       source,
    std::vector<Vec>&              points,
    std::span<const Quad>          cells,
    std::span<const unsigned char> fixed,
    Soup&                          output) {
    constexpr int       kSquarePasses = 10;
    const auto          anchor        = points;
    std::vector<Vec>    targets(points.size());
    std::vector<double> weights(points.size());
    double              sum = 0;
    for (const auto& q : cells) {
        sum += glm::length(points[q[2]] - points[q[0]]) + glm::length(points[q[1]] - points[q[3]]);
    }
    const double radius = .25 * sum / cells.size();
    if (!(radius > 0 && std::isfinite(radius))) {
        return;
    }
    for (int pass = 0; pass < kSquarePasses; ++pass) {
        std::fill(targets.begin(), targets.end(), Vec(0));
        std::fill(weights.begin(), weights.end(), 0.);
        for (const auto& q : cells) {
            const auto n      = CellNormal(points, q);
            const Vec  center = .25 * (points[q[0]] + points[q[1]] + points[q[2]] + points[q[3]]);
            auto       axis =
                .25 * (points[q[0]] - points[q[2]] + glm::cross(n, points[q[3]] - points[q[1]]));
            const auto len = glm::length(axis);
            if (!(len > 0 && std::isfinite(len))) {
                continue;
            }
            const double weight = std::clamp(radius / len, .25, 4.);
            axis *= 1. + .5 * (weight - 1.);
            const auto other  = glm::cross(n, axis);
            const Vec  dirs[] = {axis, other, -axis, -other};
            for (int j = 0; j < 4; ++j) {
                targets[q[j]] += weight * (center + dirs[j]);
                weights[q[j]] += weight;
            }
        }
        Base::ParallelFor(points.size(), 512, [&](size_t i) {
            if (fixed[i] || !(weights[i] > 0)) {
                targets[i] = points[i];
                return;
            }
            const auto t          = glm::mix(points[i], targets[i] / weights[i], .65);
            targets[i]            = glm::mix(t, source.Project(t), .9);
            const auto   a        = targets[i] - anchor[i];
            const double distance = glm::length(a);
            if (distance > radius * .85) {
                targets[i] = anchor[i] + a * (radius * .85 / distance);
            }
        });
        for (int retry = 0;; ++retry) {
            bool ok = true;
            for (const auto& q : cells) {
                const Vec normal = CellNormal(points, q);
                if (CornerBound(targets, q, normal) <
                    std::min(.24, .99 * CornerBound(points, q, normal))) {
                    ok = false;
                    for (auto v : q) {
                        targets[v] = retry < 6 ? .5 * (points[v] + targets[v]) : points[v];
                    }
                }
            }
            if (ok) {
                break;
            }
        }
        points.swap(targets);
    }

    if (!AcceptFit(anchor, points, cells, output)) {
        return;
    }
    constexpr int kResidualPasses = 3;
    for (int pass = 0; pass < kResidualPasses; ++pass) {
        if (!SampleResiduals(samples, radius, fixed, output, targets, weights)) {
            break;
        }
        const auto start = points;
        for (size_t i = 0; i < points.size(); ++i) {
            const auto step = .65 * targets[i] / (weights[i] + .6);
            points[i] += step * std::min(1., .22 * radius / std::max(1.e-30, glm::length(step)));
        }
        if (!AcceptFit(start, points, cells, output)) {
            break;
        }
    }
}

/**
 * @brief Aligns the first diagonal for interchange and checks how a reader may split a twist.
 * @param output Independently owned, oriented quad rings in publication precision.
 * @param baseline Validated coordinates before rerouting, empty on the first layout.
 * @return Whether an import using the alternate folded-face split also stays embedded.
 */
bool CheckInterchange(Soup& output, std::span<const glm::vec3> baseline = {}) {
    auto                       points = output.Vertices().View();
    auto                       ids    = output.FacesIndices().View();
    std::vector<unsigned char> hits(output.FacesCount()), touched(points.size());
    constexpr int              kAttempts = 6;
    for (int retry = 0; retry < kAttempts; ++retry) {
        /*
         * Cyclic permutation leaves the face and winding unchanged. Readers
         * that prefer the first diagonal can now use the modeling split.
         */
        for (size_t i = 0; i < ids.size(); i += 4) {
            auto*    f = ids.data() + i;
            uint32_t split[6];
            if (SplitQuad(points[f[0]], points[f[1]], points[f[2]], points[f[3]], f, split) != 6) {
                return false;
            }
            if (split[2] != f[2]) {
                std::rotate(f, f + 1, f + 4);
            }
        }
        if (MarkQuadContacts(points, ids, hits, true)) {
            return true;
        }
        if (baseline.empty()) {
            return false;
        }
        std::fill(touched.begin(), touched.end(), 0);
        for (size_t f = 0; f < hits.size(); ++f) {
            if (hits[f]) {
                for (size_t k = 0; k < 4; ++k) {
                    touched[ids[4 * f + k]] = 1;
                }
            }
        }
        for (size_t i = 0; i < points.size(); ++i) {
            if (touched[i]) {
                points[i] = retry < 4 ? glm::mix(points[i], baseline[i], .5f) : baseline[i];
            }
        }
    }
    return false;
}

/**
 * @brief Refits a rotated grid, damping regularization near creases and high curvature.
 * @param samples All source scan vertices for the reverse fit.
 * @param source Input projection tree.
 * @param points Newly routed positions.
 * @param cells Oriented cells of the candidate.
 * @param output Writable float geometry, independent of the accepted baseline.
 * @return Whether at least one iteration was accepted.
 */
bool SettleRings(
    std::span<const glm::vec3> samples,
    const TriangleProjector&   source,
    std::vector<Vec>&          points,
    std::span<const Quad>      cells,
    Soup&                      output) {
    double                sum = 0;
    std::vector<unsigned> degree(points.size());
    for (const auto& q : cells) {
        sum += glm::length(points[q[2]] - points[q[0]]) + glm::length(points[q[1]] - points[q[3]]);
        for (auto v : q) {
            ++degree[v];
        }
    }
    const double radius = .25 * sum / cells.size();
    if (!(radius > 0 && std::isfinite(radius))) {
        return false;
    }

    std::vector<Vec>    residual(points.size()), smooth(points.size()), normalSum(points.size());
    std::vector<double> weights(points.size());
    constexpr int       kPasses = 6;
    for (int pass = 0; pass < kPasses; ++pass) {
        if (!SampleResiduals(samples, radius, {}, output, residual, weights)) {
            return false;
        }
        std::fill(smooth.begin(), smooth.end(), Vec(0));
        std::fill(normalSum.begin(), normalSum.end(), Vec(0));
        for (const auto& q : cells) {
            const auto n      = CellNormal(points, q);
            const Vec  center = .25 * (points[q[0]] + points[q[1]] + points[q[2]] + points[q[3]]);
            auto       axis =
                .25 * (points[q[0]] - points[q[2]] + glm::cross(n, points[q[3]] - points[q[1]]));
            const auto length = glm::length(axis);
            if (!(length > 0)) {
                return false;
            }
            axis *= 1. + .4 * (std::clamp(radius / length, .25, 4.) - 1.);
            const auto other  = glm::cross(n, axis);
            const Vec  dirs[] = {axis, other, -axis, -other};
            for (int i = 0; i < 4; ++i) {
                const auto v = q[i];
                smooth[v] += center + dirs[i] - points[v];
                normalSum[v] += n;
            }
        }

        /*
         * Normal cancellation indicates a bend. Reduce drift there, and
         * use reverse residuals to keep narrow protrusions from shrinking.
         */
        const auto start = points;
        Base::ParallelFor(points.size(), 512, [&](size_t i) {
            if (!degree[i]) {
                return;
            }
            const double curvature = std::max(0., 1. - glm::length(normalSum[i]) / degree[i]);
            const double blend     = 1. / (1. + 30. * curvature);
            const auto   target    = points[i] + .8 * blend * smooth[i] / double(degree[i]);
            const auto   step      = .64 * residual[i] / (weights[i] + .6) +
                              glm::mix(target, source.Project(target), .04) - points[i];
            points[i] += step * std::min(1., .22 * radius / std::max(1.e-30, glm::length(step)));
        });
        if (!AcceptFit(start, points, cells, output, true)) {
            return pass > 0;
        }
    }
    return true;
}

/**
 * @brief Orders the opposing edges of each regular fan and measures intrinsic turning.
 * @param output Welded, oriented quad soup.
 * @param tracks Two pairs of opposing neighbors per vertex, invalid outside a regular fan.
 * @return Mean squared turn in radians, or infinity for a mesh without tracks.
 */
double TraceDirections(const Soup& output, std::vector<Quad>& tracks) {
    const auto            points  = output.Vertices().View();
    const auto            indices = output.FacesIndices().View();
    std::vector<Quad>     previous(points.size());
    std::vector<unsigned> degree(points.size());
    tracks.resize(points.size());
    for (size_t f = 0; f < indices.size(); f += 4) {
        for (int j = 0; j < 4; ++j) {
            const auto v = indices[f + j];
            const auto k = degree[v]++;
            if (k < 4) {
                tracks[v][k]   = indices[f + (j + 1) % 4];
                previous[v][k] = indices[f + (j + 3) % 4];
            }
        }
    }

    /*
     * Compare the two paths around the fan. Measuring the intrinsic
     * angle removes normal curvature on a smoothly bending cylinder.
     */
    double squared = 0;
    size_t count   = 0;
    for (size_t i = 0; i < points.size(); ++i) {
        auto& ring = tracks[i];
        if (degree[i] != 4) {
            ring.fill(kMissing);
            continue;
        }
        std::array<double, 4> angles{};
        for (int j = 0; j < 4; ++j) {
            const Vec a = Vec(points[ring[j]]) - Vec(points[i]);
            const Vec b = Vec(points[previous[i][j]]) - Vec(points[i]);
            angles[j]   = std::atan2(glm::length(glm::cross(a, b)), glm::dot(a, b));
            if (j < 3) {
                const auto it = std::find(ring.begin() + j + 1, ring.end(), previous[i][j]);
                if (it == ring.end()) {
                    return std::numeric_limits<double>::infinity();
                }
                std::swap(previous[i][j + 1], previous[i][it - ring.begin()]);
                std::swap(ring[j + 1], *it);
            }
        }
        const auto half = .5 * std::accumulate(angles.begin(), angles.end(), 0.);
        for (int j = 0; j < 2; ++j) {
            const auto bend = angles[j] + angles[j + 1] - half;
            squared += bend * bend;
            ++count;
        }
    }
    return count ? squared / count : std::numeric_limits<double>::infinity();
}

/**
 * @brief Reduces transverse bending while distributing the error across consecutive cells.
 * @param points Candidate positions moved in the local tangent plane.
 * @param cells Reconnected face rings.
 * @param tracks Opposite edge endpoints around regular four-way fans.
 * @param degree Incident face counts.
 * @param radius Half the mean cell diagonal.
 * @param delta Scratch displacement at each vertex.
 * @param normal Scratch sum of incident unit normals.
 * @param length Scratch sum of outgoing edge lengths.
 * @return False if a tangent frame collapses.
 */
bool Straighten(
    std::vector<Vec>&         points,
    std::span<const Quad>     cells,
    std::span<const Quad>     tracks,
    std::span<const unsigned> degree,
    double                    radius,
    std::vector<Vec>&         delta,
    std::vector<Vec>&         normal,
    std::vector<double>&      length) {
    std::fill(delta.begin(), delta.end(), Vec(0));
    std::fill(normal.begin(), normal.end(), Vec(0));
    std::fill(length.begin(), length.end(), 0.);
    const auto area = .49 * radius * radius;
    for (const auto& q : cells) {
        const auto n = CellNormal(points, q);
        for (int j = 0; j < 4; ++j) {
            const auto a = q[j], b = q[(j + 1) % 4], c = q[(j + 3) % 4];
            const Vec  x = points[b] - points[a], y = points[c] - points[a];
            const auto l = glm::length(x), m = glm::length(y);
            if (!(l > 0 && m > 0)) {
                return false;
            }
            normal[a] += n;
            length[a] += l;

            /*
             * Penalize deviation from a right angle and large local area changes.
             * The three corner forces sum to zero before projection.
             */
            const Vec    u = x / l, v = y / m;
            const auto   cosine = glm::dot(u, v);
            const double w      = .36 * std::min(l, m) * cosine;
            const Vec    h = w * (v - cosine * u), g = w * (u - cosine * v);
            delta[a] += h + g;
            delta[b] -= h;
            delta[c] -= g;
            const double jacobian = glm::dot(n, glm::cross(x, y));
            const double spread   = .12 * std::clamp(jacobian / area - 1., -.8, 2.);
            const Vec    ax = spread * glm::cross(y, n), ay = spread * glm::cross(n, x);
            delta[a] += ax + ay;
            delta[b] -= ax;
            delta[c] -= ay;
            delta[a] += .08 * (x + y);
        }
    }

    for (size_t i = 0; i < points.size(); ++i) {
        if (degree[i] != 4) {
            continue;
        }
        for (int k = 0; k < 2; ++k) {
            const Index a = tracks[i][k], b = tracks[i][k + 2];
            const Vec   x = points[a] - points[i], y = points[b] - points[i];
            const auto  l = glm::length(x), m = glm::length(y);
            const Vec   u = x / l, v = y / m;
            const auto  side   = glm::cross(normal[i], u - v);
            const auto  square = glm::dot(side, side);
            if (!(square > 1.e-16)) {
                continue;
            }
            const auto offset = glm::dot(side, u + v) / square * side * std::min(l, m);
            delta[i] += 2. * offset;
            delta[a] -= offset;
            delta[b] -= offset;
        }
    }

    /*
     * Limit displacement by the local edge length and the normal spread.
     * A folded fan can have a vanishing normal. Leave that vertex fixed.
     */
    for (size_t i = 0; i < points.size(); ++i) {
        const double norm = glm::length(normal[i]);
        if (!(norm > 1.e-8)) {
            continue;
        }
        const auto bend    = std::max(0., 1. - norm / degree[i]);
        const auto axis    = normal[i] / norm;
        const auto tangent = delta[i] - axis * glm::dot(delta[i], axis);
        const auto scale =
            std::min(.042, .15 * (length[i] / degree[i]) / std::max(glm::length(tangent), 1.e-20));
        points[i] += scale * tangent / (1. + 10. * bend);
    }
    return true;
}

/**
 * @brief Alternates intrinsic straightening with fitting the source scan from both sides.
 * @param samples Source positions used to fit small protrusions.
 * @param source Source triangle projector.
 * @param points Mutable double precision candidate.
 * @param cells Reconnected quadrilaterals.
 * @param output Candidate soup synchronized after each accepted fit.
 * @return Whether the new edge directions can be evaluated safely.
 */
bool FitTracks(
    std::span<const glm::vec3> samples,
    const TriangleProjector&   source,
    std::vector<Vec>&          points,
    std::span<const Quad>      cells,
    Soup&                      output) {
    const auto        n = points.size();
    std::vector<Quad> tracks;
    if (!std::isfinite(TraceDirections(output, tracks))) {
        return false;
    }
    std::vector<unsigned> degree(n);
    double                radius = 0;
    for (const auto& c : cells) {
        for (auto v : c) {
            ++degree[v];
        }
        radius +=
            glm::length(points[c[2]] - points[c[0]]) + glm::length(points[c[1]] - points[c[3]]);
    }
    radius *= .25 / cells.size();
    if (!(radius > 0 && std::isfinite(radius))) {
        return false;
    }

    std::vector<Vec>    delta(n), normal(n), targets(n);
    std::vector<double> weights(n), length(n);
    constexpr int       kPasses = 8;
    for (int pass = 0; pass <= kPasses; ++pass) {
        if (!SampleResiduals(samples, radius, {}, output, targets, weights)) {
            return false;
        }
        const auto start = points;
        if (pass < kPasses) {
            for (int step = 0; step < 4; ++step) {
                if (!Straighten(points, cells, tracks, degree, radius, delta, normal, length)) {
                    return false;
                }
            }
        }
        Base::ParallelFor(n, 512, [&](size_t i) {
            const auto target =
                glm::mix(points[i], source.Project(points[i]), pass < kPasses ? .085 : .08);
            const auto move = target - start[i] + 1.16 * targets[i] / (weights[i] + .6);
            points[i] =
                start[i] + move * std::min(1., .24 * radius / std::max(1.e-30, glm::length(move)));
        });
        if (!AcceptFit(start, points, cells, output, true)) {
            return pass > 0;
        }
    }
    return true;
}

}

/**
 * @brief Measures the bending of opposite edges in four-way vertex fans.
 * @param mesh Closed, audited all-quad mesh.
 * @return Mean squared intrinsic change of direction, or infinity if no fan is regular.
 */
double TrackBending(const Soup& mesh) {
    std::vector<Quad> tracks;
    return TraceDirections(mesh, tracks);
}

/**
 * @brief Stages a new edge layout without writing into the accepted shape.
 * @param samples Vertices of the input scan.
 * @param source Original triangle projector.
 * @param baseline Unconstrained closed quad mesh that passed the geometric audit.
 * @param strips Whether to retile three adjoining cells before fitting their edge directions.
 * @return Independently owned candidate, or null if the edit could not be fitted.
 */
std::shared_ptr<Soup> Reflow(
    std::span<const glm::vec3> samples,
    const TriangleProjector&   source,
    const Soup&                baseline,
    bool                       strips) {
    const auto        vertices = baseline.Vertices().View();
    const auto        ids      = baseline.FacesIndices().View();
    std::vector<Vec>  points(vertices.begin(), vertices.end());
    std::vector<Quad> cells(baseline.FacesCount());
    for (size_t i = 0; i < cells.size(); ++i) {
        std::copy_n(ids.begin() + 4 * i, 4, cells[i].begin());
    }
    auto result = std::make_shared<Soup>(points.size(), 0, 0, 0, 0, ids.size(), 0, cells.size(), 0);
    std::copy(vertices.begin(), vertices.end(), result->Vertices().View().begin());
    std::copy(ids.begin(), ids.end(), result->FacesIndices().View().begin());
    auto sizes = result->FacesVerticesCount().View();
    std::fill(sizes.begin(), sizes.end(), 4u);
    if (!RotateEdges(source, points, cells, *result, strips)) {
        return {};
    }
    if (strips) {
        if (!FitTracks(samples, source, points, cells, *result)) {
            return {};
        }
        MatchSignedVolume(source, *result);
        std::vector<Quad> tracks;
        const double      initial = TraceDirections(baseline, tracks);
        if (!CheckInterchange(*result, vertices) || !(TraceDirections(*result, tracks) < initial)) {
            return {};
        }
    } else if (
        !SettleRings(samples, source, points, cells, *result) ||
        !CheckInterchange(*result, vertices)) {
        return {};
    }
    return result;
}

/**
 * @brief Emits bilinear patches with shared side samples and optional surface relaxation.
 * @param source Original mesh acceleration structure.
 * @param field Solved positions and spacing.
 * @param patches Four-sided domains.
 * @param sharp Whether to constrain crease samples.
 * @param boundary Whether to lock open sides.
 * @param regular Whether to keep the original patch coordinates without relaxation.
 * @param limit Hard upper bound across the entire output.
 * @param samples Source vertices for bidirectional fitting of strongly reduced scans.
 * @param profile Whether a two-cap profile needs signed volume compensation.
 * @return Resulting quad soup or null if the grid cannot be represented.
 */
std::shared_ptr<Soup> Resample(
    const TriangleProjector&   source,
    const Field&               field,
    std::span<const Quad>      patches,
    bool                       sharp,
    bool                       boundary,
    bool                       regular,
    size_t                     limit,
    std::span<const glm::vec3> samples,
    bool                       profile) {
    if (patches.empty() || patches.size() > limit) {
        return {};
    }
    std::unordered_map<uint64_t, Side> sides;
    sides.reserve(patches.size() * 2);
    const auto lengths = Lengths(patches, field, limit, sides);
    if (lengths.empty()) {
        return {};
    }
    uint64_t count = 0;
    for (size_t i = 0; i < patches.size(); ++i) {
        count += uint64_t(lengths[i * 2]) * lengths[i * 2 + 1];
        if (count > limit || count > kMissing / 4) {
            return {};
        }
    }
    std::vector<Vec>           points;
    std::vector<Quad>          cells;
    std::vector<unsigned char> fixed;
    std::vector<Index>         remap(field.points_.size(), kMissing);
    points.reserve(count);
    cells.reserve(count);
    fixed.reserve(count);
    auto add = [&](Vec position, bool lock) {
        const Index id = points.size();
        points.push_back(position);
        fixed.push_back(lock);
        return id;
    };
    std::vector<Index> grid;
    for (Index f = 0; f < patches.size(); ++f) {
        const auto& q     = patches[f];
        const auto  width = lengths[f * 2], height = lengths[f * 2 + 1], stride = width + 1;
        grid.resize(stride * (height + 1));
        const auto normal = CellNormal(field.points_, q);
        for (int j = 0; j < 4; ++j) {
            const auto a = q[j], b = q[(j + 1) % 4];
            auto&      side = sides.at(Key(a, b));
            const auto g    = side.neighbor_;
            const bool lock =
                field.constraints_.contains(Key(a, b)) ||
                (g == kMissing
                     ? boundary
                     : (sharp && glm::dot(
                                     CellNormal(field.points_, patches[side.edge_ / 4]),
                                     CellNormal(field.points_, patches[g])) < field.sharp_cosine_));
            const auto n       = j % 2 ? height : width;
            const bool reverse = side.edge_ / 4 != f;
            if (!reverse) {
                side.first_ = points.size();
                for (Index i = 1; i < n; ++i) {
                    add(glm::mix(field.points_[a], field.points_[b], double(i) / n), lock);
                }
            }

            for (Index i = 0; i <= n; ++i) {
                Index id;
                if (i == 0 || i == n) {
                    const auto vertex = i == 0 ? a : b;
                    auto&      index  = remap[vertex];
                    if (index == kMissing) {
                        index = add(field.points_[vertex], lock);
                    }
                    fixed[index] |= lock;
                    id = index;
                } else {
                    id = side.first_ + (reverse ? n - i : i) - 1;
                }
                const auto offset = j == 0   ? i
                                    : j == 1 ? i * stride + width
                                    : j == 2 ? height * stride + width - i
                                             : (height - i) * stride;
                grid[offset]      = id;
            }
        }

        for (Index y = 1; y < height; ++y) {
            const Vec left = points[grid[y * stride]], right = points[grid[y * stride + width]];
            for (Index x = 1; x < width; ++x) {
                grid[y * stride + x] = add(glm::mix(left, right, double(x) / width), false);
            }
        }

        for (Index y = 0; y < height; ++y) {
            for (Index x = 0; x < width; ++x) {
                const auto i = y * stride + x;
                const Quad cell{grid[i], grid[i + 1], grid[i + 1 + stride], grid[i + stride]};
                if (!CornerBound(points, cell, normal)) {
                    return {};
                }
                cells.push_back(cell);
            }
        }
    }
    std::vector<Vec> anchor;
    if (!regular && !samples.empty()) {
        anchor = points;
    }
    if (!regular && !Relax(source, points, cells, fixed, !samples.empty())) {
        return {};
    }
    auto output =
        std::make_shared<Soup>(points.size(), 0, 0, 0, 0, 4 * cells.size(), 0, cells.size(), 0);
    auto vertices = output->Vertices().View();
    auto indices  = output->FacesIndices().View();
    auto sizes    = output->FacesVerticesCount().View();
    std::transform(points.begin(), points.end(), vertices.begin(), [](const Vec& point) {
        return glm::vec3(point);
    });
    std::fill(sizes.begin(), sizes.end(), 4u);
    for (size_t i = 0; i < cells.size(); ++i) {
        std::copy(cells[i].begin(), cells[i].end(), indices.begin() + 4 * i);
    }
    if (!anchor.empty()) {
        if (Retract(anchor, points, cells, *output)) {
            points.assign(vertices.begin(), vertices.end());
            FitSquares(samples, source, points, cells, fixed, *output);
        }
    }
    if (profile) {
        MatchSignedVolume(source, *output);
        if (!CheckInterchange(*output)) {
            return {};
        }
    }
    return output;
}
}
