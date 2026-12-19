/**
 * @file quad-audit.cc
 * @brief Certifies topology and protected polylines and measures both projection directions.
 */

#include "quad-audit.h"

#include "base/parallel/parallel.h"
#include "soup/packed-contact.h"
#include "tessellation/quad-split.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <tuple>
#include <unordered_map>
#include <utility>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {

namespace {

/**
 * @brief Per-component Euler characteristic, boundary loop count and signed volume.
 */
using Signature = std::vector<std::tuple<int64_t, size_t, double, Index>>;

/**
 * @brief Computes topological type independently of vertex and face order.
 * @param points Indexed surface coordinates.
 * @param indices Packed face stream, already checked for manifold connectivity.
 * @param degree Three on the source or four on the result.
 * @param triangles Exact triangulation used for contact tests.
 * @param closed Whether the surface is already known to have no boundary.
 * @param irregular Optional interior valence defect count.
 * @param roots Optional per-vertex component roots in mesh order.
 * @return Sorted component invariants for orientable manifolds.
 */
template <typename Positions>
Signature Components(
    const Positions&       points,
    std::span<const Index> indices,
    unsigned               degree,
    std::span<const Index> triangles,
    bool                   closed,
    size_t*                irregular,
    std::vector<Index>*    roots = nullptr) {
    const size_t       size = points.size();
    std::vector<Index> root(size), counts(size), next(size, UINT32_MAX);
    std::iota(root.begin(), root.end(), 0u);
    const auto find = [&](Index v) {
        while (v != root[v]) {
            root[v] = root[root[v]];
            v       = root[v];
        }
        return v;
    };
    std::unordered_map<uint64_t, Index> rim;
    if (!closed) {
        rim.reserve(indices.size() / 2);
    }
    for (size_t i = 0; i < indices.size(); i += degree) {
        for (unsigned j = 0; j < degree; ++j) {
            const auto a = indices[i + j], b = indices[i + (j + 1) % degree];
            ++counts[a];
            const auto u = find(a), v = find(b);
            root[std::max(u, v)] = std::min(u, v);
            if (closed) {
                continue;
            }
            const auto [it, inserted] = rim.emplace(Key(a, b), a);
            if (!inserted) {
                rim.erase(it);
            }
        }
    }
    for (auto [key, v] : rim) {
        next[v] = Index(key) ^ Index(key >> 32) ^ v;
    }
    std::vector<int64_t>       balance(size);
    std::vector<size_t>        loops(size);
    std::vector<unsigned char> seen(size);
    for (Index v = 0; v < size; ++v) {
        const auto component = find(v);
        balance[component] += 2 - int64_t(counts[v]) - (next[v] != UINT32_MAX);
        if (next[v] == UINT32_MAX) {
            if (irregular && counts[v] != 4) {
                ++*irregular;
            }
        } else if (!seen[v]) {
            ++loops[component];
            for (Index w = v; w != UINT32_MAX && !seen[w]; w = next[w]) {
                seen[w] = 1;
            }
        }
    }
    for (size_t i = 0; i < indices.size(); i += degree) {
        balance[root[indices[i]]] += 2;
    }
    /*
     * Accumulate relative to a local origin. Opposite-winding cavities
     * must keep their own sign even when the total volume barely changes.
     */
    std::vector<double> volumes(size);
    for (size_t i = 0; i < triangles.size(); i += 3) {
        const auto component = root[triangles[i]];
        if (!loops[component]) {
            const Vec base = points[component];
            const Vec a    = Vec(points[triangles[i]]) - base,
                      b    = Vec(points[triangles[i + 1]]) - base;
            const Vec c    = Vec(points[triangles[i + 2]]) - base;
            volumes[component] += glm::dot(a, glm::cross(b, c));
        }
    }
    Signature result;
    for (Index v = 0; v < size; ++v) {
        if (v == root[v] && counts[v]) {
            result.emplace_back(balance[v] / 2, loops[v], volumes[v] / 6, v);
        }
    }
    if (roots) {
        *roots = std::move(root);
    }
    std::sort(result.begin(), result.end());
    return result;
}

/**
 * @brief Ensures each original straight feature run is still a connected chain of edges.
 * @param original Input constraints in original precision.
 * @param soup Final welded polygon mesh.
 * @param report Number of complete protected runs.
 * @return False for a missing corner, broken chain or off-axis segment.
 */
bool Features(const Field& original, const Soup& soup, QuadReport& report) {
    if (original.constraints_.empty()) {
        return true;
    }
    const auto                      points = soup.Vertices().View();
    const auto                      ids    = soup.FacesIndices().View();
    std::vector<std::vector<Index>> links(original.points_.size());
    for (auto key : original.constraints_) {
        const auto a = Index(key >> 32), b = Index(key);
        links[a].push_back(b);
        links[b].push_back(a);
    }
    std::vector<unsigned char>            corners(links.size());
    std::map<std::array<float, 3>, Index> anchors;
    const auto  key       = [](glm::vec3 p) { return std::array<float, 3>{p.x, p.y, p.z}; };
    const auto& positions = original.points_;
    for (Index i = 0; i < links.size(); ++i) {
        const auto& adjacent = links[i];
        if (adjacent.empty()) {
            continue;
        }
        if (adjacent.size() == 2) {
            const auto a = glm::normalize(positions[adjacent[0]] - positions[i]);
            const auto b = glm::normalize(positions[adjacent[1]] - positions[i]);
            if (glm::dot(a, b) < -1. + 2.e-12) {
                continue;
            }
        }
        corners[i] = 1;
        anchors.emplace(key(glm::vec3(positions[i])), UINT32_MAX);
    }
    for (Index i = 0; i < points.size(); ++i) {
        auto it = anchors.find(key(points[i]));
        if (it != anchors.end()) {
            it->second = i;
        }
    }
    std::vector<Index> head(points.size(), UINT32_MAX), next(ids.size());
    for (Index i = 0; i < ids.size(); ++i) {
        next[i]      = head[ids[i]];
        head[ids[i]] = i;
    }
    for (Index start = 0; start < links.size(); ++start) {
        if (!corners[start]) {
            continue;
        }
        const auto origin = positions[start];
        const auto first  = anchors.at(key(glm::vec3(origin)));
        if (first == UINT32_MAX) {
            return false;
        }
        for (Index end : links[start]) {
            Index previous = start;
            while (!corners[end]) {
                const auto& adjacent = links[end];
                const Index to       = adjacent[0] == previous ? adjacent[1] : adjacent[0];
                previous             = end;
                end                  = to;
            }
            if (end <= start) {
                continue;
            }
            const auto   last      = anchors.at(key(glm::vec3(positions[end])));
            const Vec    axis      = positions[end] - origin;
            const double length    = glm::length(axis);
            const double tolerance = std::max(2.e-6 * length, 4.e-7 * report.scale_);
            if (last == UINT32_MAX || !(length > 0)) {
                return false;
            }
            ++report.feature_chains_;
            Index  at       = first;
            double progress = 0;
            while (at != last) {
                const auto before = at;
                for (Index i = head[before]; i != UINT32_MAX; i = next[i]) {
                    for (auto d : {1u, 3u}) {
                        const auto   v     = ids[(i & ~3u) + ((i + d) & 3u)];
                        const auto   delta = Vec(points[v]) - origin;
                        const double t     = glm::dot(delta, axis) / glm::dot(axis, axis);
                        if (t > progress && t <= 1 && glm::length(delta - axis * t) <= tolerance) {
                            at       = v;
                            progress = t;
                        }
                    }
                }
                if (at == before) {
                    return false;
                }
            }
        }
    }
    return true;
}

}

/**
 * @brief Computes cell metrics using corner signs relative to each polygon normal.
 * @param soup Packed four-corner faces.
 * @param report Destination for dimensionless distortion statistics.
 * @return False on a folded, collapsed or nearly collinear corner.
 */
bool MeasureCells(const Soup& soup, QuadReport& report) {
    report.faces_     = soup.FacesCount();
    const auto points = soup.Vertices().View();
    const auto ids    = soup.FacesIndices().View();
    double     edges = 0, squares = 0, areas = 0, areasSquared = 0;
    for (size_t i = 0; i < ids.size(); i += 4) {
        const std::array<Vec, 4> p{
            points[ids[i]], points[ids[i + 1]], points[ids[i + 2]], points[ids[i + 3]]};
        const auto normal = glm::normalize(glm::cross(p[2] - p[0], p[3] - p[1]));
        double     low = std::numeric_limits<double>::max(), high = 0;
        for (size_t j = 0; j < 4; ++j) {
            const auto   u = p[(j + 1) % 4] - p[j], v = p[(j + 3) % 4] - p[j];
            const double a    = glm::length(u);
            const double sine = glm::dot(normal, glm::cross(u, v)) / (a * glm::length(v));
            if (!(sine > .04)) {
                return false;
            }
            report.min_jacobian_ = std::min(report.min_jacobian_, sine);
            low                  = std::min(low, a);
            high                 = std::max(high, a);
            edges += a;
            squares += a * a;
        }
        report.max_aspect_ = std::max(report.max_aspect_, high / low);
        const double area  = .5 * (glm::length(glm::cross(p[1] - p[0], p[2] - p[0])) +
                                  glm::length(glm::cross(p[2] - p[0], p[3] - p[0])));
        areas += area;
        areasSquared += area * area;
    }
    report.edge_cv_ = std::sqrt(std::max(0., squares * ids.size() / (edges * edges) - 1));
    report.area_cv_ = std::sqrt(std::max(0., areasSquared * report.faces_ / (areas * areas) - 1));
    return std::isfinite(report.max_aspect_);
}

namespace {

/**
 * @brief Samples both interiors and edges to detect missing and extra geometry.
 * @param points Indexed source of samples.
 * @param indices Triangle list used for actual surface evaluation.
 * @param closed Whether reverse edge samples are known duplicates.
 * @param to Destination surface for closest point queries.
 * @param mean Optional mean squared distance weighted by source triangle area.
 * @param dense Use six intervals per edge when evaluating the weighted error.
 * @return Maximum sampled distance, without claiming a continuous Hausdorff bound.
 */
template <typename Positions>
double Distance(
    const Positions&         points,
    std::span<const Index>   indices,
    bool                     closed,
    const TriangleProjector& to,
    double*                  mean,
    bool                     dense = false) {
    const size_t        count  = indices.size() / 3;
    constexpr size_t    kBatch = 128;
    std::vector<double> worst((std::max(count, points.size()) + kBatch - 1) / kBatch);
    std::vector<double> sums(mean ? worst.size() : 0), areas(sums.size());
    Base::ParallelFor(worst.size(), 1, [&](size_t batch) {
        double     peak  = 0;
        const auto check = [&](const Vec& p) {
            const auto delta   = p - to.Project(p);
            const auto squared = glm::dot(delta, delta);
            peak               = std::max(peak, squared);
            return squared;
        };
        /*
         * Peak-only queries visit each vertex once and sample the halfedge
         * with increasing indices. Area weights require all samples
         * of each triangle, including those shared across neighboring cells.
         */
        const auto end = (batch + 1) * kBatch;
        if (!mean) {
            for (size_t i = batch * kBatch; i < std::min(points.size(), end); ++i) {
                check(points[i]);
            }
        }
        double sum = 0, area = 0;
        for (size_t i = batch * kBatch; i < std::min(count, end); ++i) {
            const auto u = indices[3 * i], v = indices[3 * i + 1], w = indices[3 * i + 2];
            const Vec  a = points[u], b = points[v], c = points[w];
            if (mean) {
                const auto weight = glm::length(glm::cross(b - a, c - a));
                double     local  = 0;
                if (dense) {
                    /*
                     * The six-interval grid contains corners, edge midpoints
                     * and the centroid plus 21 independent probes.
                     */
                    for (int j = 0; j <= 6; ++j) {
                        for (int k = 0; k <= 6 - j; ++k) {
                            local +=
                                check((double(j) * a + double(k) * b + double(6 - j - k) * c) / 6.);
                        }
                    }
                    area += 28 * weight;
                } else {
                    for (const auto p :
                         {a, b, c, (a + b) * .5, (a + c) * .5, (b + c) * .5, (a + b + c) / 3.}) {
                        local += check(p);
                    }
                    area += 7 * weight;
                }
                sum += weight * local;
                continue;
            }
            if (!closed || u < v) {
                check((a + b) * .5);
            }
            if (!closed || v < w) {
                check((b + c) * .5);
            }
            if (!closed || w < u) {
                check((a + c) * .5);
            }
            check((a + b + c) / 3.);
        }
        worst[batch] = peak;
        if (mean) {
            sums[batch]  = sum;
            areas[batch] = area;
        }
    });
    if (mean) {
        *mean = std::accumulate(sums.begin(), sums.end(), 0.) /
                std::accumulate(areas.begin(), areas.end(), 0.);
    }
    return std::sqrt(*std::max_element(worst.begin(), worst.end()));
}

}

/**
 * @brief Selects publication diagonals for previously validated cell indices.
 * @param points Current coordinates.
 * @param ids Four cyclic indices per face.
 * @param triangles Storage for six indices per face.
 * @return False if any quad cannot be split into two triangles.
 */
bool TriangulateCells(
    std::span<const glm::vec3> points,
    std::span<const Index>     ids,
    std::span<Index>           triangles) {
    if (ids.size() % 4 || triangles.size() != ids.size() / 4 * 6) {
        return false;
    }
    for (size_t i = 0; i < ids.size(); i += 4) {
        const auto* q = ids.data() + i;
        if (SplitQuad(
                points[q[0]],
                points[q[1]],
                points[q[2]],
                points[q[3]],
                q,
                triangles.data() + i / 4 * 6) != 6) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Resamples an audited output on a denser triangular lattice.
 * @param original Unreduced reference triangles.
 * @param source Reference projection index.
 * @param mesh Audited, closed quad layout in publication precision.
 * @return Directed peak distances and area-weighted RMS, or no value for an invalid split.
 */
std::optional<SurfaceError>
MeasureDense(const Field& original, const TriangleProjector& source, const Soup& mesh) {
    const auto         points = mesh.Vertices().View();
    const auto         ids    = mesh.FacesIndices().View();
    std::vector<Index> triangles(mesh.FacesCount() * 6);
    if (!TriangulateCells(points, ids, triangles)) {
        return std::nullopt;
    }
    const TriangleProjector result(points, triangles);
    double                  forward = 0, reverse = 0;
    SurfaceError            error;
    error.source_ = Distance(original.points_, original.corners_, true, result, &forward, true);
    error.result_ = Distance(points, triangles, true, source, &reverse, true);
    error.rms_    = std::sqrt(.5 * (forward + reverse));
    return error;
}

/**
 * @brief Offsets each fitted shell in its own normal direction to recover lost volume.
 * @param original Oriented reference surface.
 * @param mesh Independently owned candidate, still subject to the full audit.
 * @param locked Vertices that must remain fixed, or an empty span for full mobility.
 * @return Whether the correction could be computed on every shell.
 */
bool RestoreShellVolumes(const Field& original, Soup& mesh, std::span<const unsigned char> locked) {
    auto       points = mesh.Vertices().View();
    const auto ids    = mesh.FacesIndices().View();
    if (!locked.empty() && locked.size() != points.size()) {
        return false;
    }
    const auto source =
        Components(original.points_, original.corners_, 3, original.corners_, true, nullptr);
    std::vector<Index>  root, triangles(ids.size() / 4 * 6);
    std::vector<Vec>    normals(points.size());
    std::vector<double> length(points.size()), area(points.size()), offset(points.size());
    constexpr int       kIterations = 6;
    for (int iteration = 0; iteration < kIterations; ++iteration) {
        std::fill(normals.begin(), normals.end(), Vec(0));
        std::fill(length.begin(), length.end(), std::numeric_limits<double>::max());
        std::fill(area.begin(), area.end(), 0.);
        if (!TriangulateCells(points, ids, triangles)) {
            return false;
        }
        const auto shells = Components(points, ids, 4, triangles, true, nullptr, &root);
        if (shells.size() != source.size()) {
            return false;
        }
        /*
         * The sum of incident area vectors is the derivative of six
         * times the signed volume. Normalize per vertex so dense rows
         * move by the same thickness as their sparse neighbors.
         */
        for (size_t i = 0; i < triangles.size(); i += 3) {
            const auto a = triangles[i], b = triangles[i + 1], c = triangles[i + 2];
            const Vec  p = points[a], q = points[b], r = points[c];
            const Vec  normal = glm::cross(q - p, r - p);
            for (auto v : {a, b, c}) {
                normals[v] += normal;
            }
            length[a] = std::min(length[a], glm::length(q - p));
            length[b] = std::min(length[b], glm::length(r - q));
            length[c] = std::min(length[c], glm::length(p - r));
        }
        for (Index v = 0; v < points.size(); ++v) {
            if (!locked.empty() && locked[v]) {
                normals[v] = Vec(0);
                continue;
            }
            const double size = glm::length(normals[v]);
            if (!(size > 0)) {
                return false;
            }
            area[root[v]] += size;
            normals[v] /= size;
        }
        bool ready = true;
        for (size_t i = 0; i < shells.size(); ++i) {
            const auto [chi, loops, volume, base] = shells[i];
            const double target                   = std::get<2>(source[i]);
            if (chi != std::get<0>(source[i]) || loops || !(volume * target > 0)) {
                return false;
            }
            if (!(area[base] > 0)) {
                return false;
            }
            offset[base] = 6. * (target - volume) / area[base];
            if (std::abs(volume / target - 1.) > 1.e-7) {
                ready = false;
            }
        }
        if (ready) {
            break;
        }
        for (Index v = 0; v < points.size(); ++v) {
            const auto step = std::clamp(offset[root[v]], -.15 * length[v], .15 * length[v]);
            points[v]       = glm::vec3(Vec(points[v]) + step * normals[v]);
        }
    }
    return true;
}

/**
 * @brief Audits the exact mesh to be returned before changing the published result.
 * @param original Unmodified input triangle graph.
 * @param source Source acceleration structure.
 * @param soup Packed all-quad output.
 * @param closed Whether to reject every boundary.
 * @param volumeLimit Maximum per-shell fractional volume drift.
 * @param report Error limits and final measured quality.
 * @param rms Optional two-sided, area-weighted error for comparing fixed layouts.
 * @return True only on a complete valid conversion.
 */
bool Audit(
    const Field&             original,
    const TriangleProjector& source,
    const Soup&              soup,
    bool                     closed,
    double                   volumeLimit,
    QuadReport&              report,
    double*                  rms) {
    report.faces_             = soup.FacesCount();
    report.status_            = QuadStatus::TOPOLOGY;
    const auto         ids    = soup.FacesIndices().View();
    const auto         points = soup.Vertices().View();
    std::vector<Index> triangles;
    report.watertight_ = soup.IsManifoldSurface(true);
    if (ids.size() != 4 * report.faces_ ||
        (!report.watertight_ && (closed || !soup.IsManifoldSurface(false))) ||
        !EmbeddedPolygons(points, ids, report.faces_, &triangles)) {
        return false;
    }
    const auto before =
        Components(original.points_, original.corners_, 3, original.corners_, closed, nullptr);
    const auto after =
        Components(points, ids, 4, triangles, report.watertight_, &report.irregular_vertices_);
    if (before.size() != after.size()) {
        return false;
    }
    for (size_t i = 0; i < before.size(); ++i) {
        const auto [chi, loops, volume, sourceRoot]             = before[i];
        const auto [nextChi, nextLoops, nextVolume, resultRoot] = after[i];
        if (chi != nextChi || loops != nextLoops) {
            return false;
        }
        if (!loops) {
            if (!(volume * nextVolume > 0)) {
                return false;
            }
            report.volume_error_ =
                std::max(report.volume_error_, std::abs(nextVolume / volume - 1));
        }
    }
    if (report.volume_error_ > volumeLimit) {
        report.status_ = QuadStatus::DEVIATION;
        return false;
    }
    report.status_ = QuadStatus::FEATURE;
    if (!Features(original, soup, report)) {
        return false;
    }
    report.status_ = QuadStatus::DISTORTION;
    if (!MeasureCells(soup, report)) {
        return false;
    }
    const TriangleProjector result(points, triangles);
    report.status_ = QuadStatus::DEVIATION;
    double forward = 0, reverse = 0;
    report.source_error_ =
        Distance(original.points_, original.corners_, closed, result, rms ? &forward : nullptr);
    report.result_error_ =
        Distance(points, triangles, report.watertight_, source, rms ? &reverse : nullptr);
    if (rms) {
        *rms = std::sqrt(.5 * (forward + reverse));
        if (!std::isfinite(*rms)) {
            return false;
        }
    }
    if (std::max(report.source_error_, report.result_error_) > report.max_error_) {
        return false;
    }
    report.status_ = QuadStatus::SUCCESS;
    return true;
}

}
