/**
 * @file quad-refine.cc
 * @brief Fits the interiors of fixed quad cells against a full-resolution reference.
 */

#include "quad-refine.h"

#include "quad-balance.h"
#include "base/parallel/parallel.h"
#include "soup/packed-contact.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

namespace XOS::TS::Detail::Grid {
namespace {

/**
 * @brief Assembles a lumped least squares step from both surfaces.
 * @param original Full-resolution source graph.
 * @param source Original triangle projector.
 * @param mesh Audited quad placement to improve.
 * @param peak Larger of the two directed sample distances.
 * @param move Per-vertex displacement, in model units.
 * @return False if a face cannot be triangulated.
 */
bool Corrections(
    const Field&             original,
    const TriangleProjector& source,
    const Soup&              mesh,
    double                   peak,
    std::vector<Vec>&        move) {
    const auto         points = mesh.Vertices().View();
    const auto         ids    = mesh.FacesIndices().View();
    std::vector<Index> triangles(mesh.FacesCount() * 6);
    if (!TriangulateCells(points, ids, triangles)) {
        return false;
    }
    const TriangleProjector result(points, triangles);

    /*
     * Split each source triangle's area between its vertices. A finely
     * scanned patch must not outweigh a sparsely sampled protrusion.
     */
    std::vector<double> weights(original.points_.size()), mass(points.size());
    for (size_t i = 0; i < source.Count(); ++i) {
        const auto [a, b, c] = source.Face(i);
        const double weight  = glm::length(glm::cross(b - a, c - a)) / 3.;
        for (int j = 0; j < 3; ++j) {
            weights[original.corners_[3 * i + j]] += weight;
        }
    }
    const auto scatter = [&](size_t f, Vec coords, Vec delta, double weight) {
        /*
         * Raise the influence of the largest residuals while keeping
         * the area term nonzero in regions that already fit well.
         */
        const double fraction = glm::dot(delta, delta) / (peak * peak);
        const double gain     = weight * (1. + 48. * fraction * fraction);
        for (int j = 0; j < 3; ++j) {
            const auto   v = triangles[3 * f + j];
            const double w = std::clamp(coords[j], 0., 1.) * gain;
            move[v] += w * delta;
            mass[v] += w;
        }
    };

    /*
     * Bound working memory independently of the scan size. Reduce each
     * batch in index order so both threading modes use the same sums.
     */
    constexpr size_t                    kBatch = 8192;
    std::vector<std::pair<Vec, size_t>> hits(std::min(kBatch, weights.size()));
    for (size_t first = 0; first < weights.size(); first += kBatch) {
        const size_t size = std::min(kBatch, weights.size() - first);
        Base::ParallelFor(size, 256, [&](size_t i) {
            auto& [point, f] = hits[i];
            point            = result.Project(original.points_[first + i], &f);
        });
        for (size_t i = 0; i < size; ++i) {
            const auto& [p, f]   = hits[i];
            const auto [a, b, c] = result.Face(f);
            const auto   n       = glm::cross(b - a, c - a);
            const double scale   = glm::dot(n, n);
            if (!(scale > 0)) {
                return false;
            }
            const double u = glm::dot(glm::cross(b - p, c - p), n) / scale;
            const double v = glm::dot(glm::cross(c - p, a - p), n) / scale;
            scatter(f, {u, v, 1. - u - v}, original.points_[first + i] - p, weights[first + i]);
        }
    }

    /*
     * Vertices alone cannot detect a long chord crossing a concavity.
     * Distribute edge and interior residuals to their three endpoints.
     */
    constexpr std::array<Vec, 7> kSamples{
        {{1, 0, 0},
         {0, 1, 0},
         {0, 0, 1},
         {.5, .5, 0},
         {0, .5, .5},
         {.5, 0, .5},
         {1. / 3., 1. / 3., 1. / 3.}}
    };
    std::vector<std::array<Vec, 7>> reverse(std::min(kBatch, result.Count()));
    for (size_t first = 0; first < result.Count(); first += kBatch) {
        const auto size = std::min(kBatch, result.Count() - first);
        Base::ParallelFor(size, 64, [&](size_t i) {
            const auto [a, b, c] = result.Face(first + i);
            for (size_t j = 0; j < kSamples.size(); ++j) {
                const auto w  = kSamples[j];
                const Vec  p  = w.x * a + w.y * b + w.z * c;
                reverse[i][j] = source.Project(p) - p;
            }
        });
        for (size_t i = 0; i < size; ++i) {
            const auto [a, b, c] = result.Face(first + i);
            const double weight  = glm::length(glm::cross(b - a, c - a)) / kSamples.size();
            for (size_t j = 0; j < kSamples.size(); ++j) {
                scatter(first + i, kSamples[j], reverse[i][j], weight);
            }
        }
    }
    for (size_t i = 0; i < mass.size(); ++i) {
        if (mass[i] > 0) {
            move[i] /= mass[i];
        }
    }
    return true;
}

/**
 * @brief Removes components of a proposed displacement that increase cell distortion.
 * @param mesh Current closed layout.
 * @param move Candidate displacement in model units, adjusted in place.
 */
void Constrain(const Soup& mesh, std::vector<Vec>& move) {
    const auto points = mesh.Vertices().View();
    const auto ids    = mesh.FacesIndices().View();
    const auto n      = points.size();

    /*
     * The gradient of the squared coefficient of variation has the
     * sign of x - sum(x*x) / sum(x) for each edge or cell measure x.
     */
    double                edges = 0, squared = 0, areas = 0, squares = 0;
    std::vector<double>   shortest(n, std::numeric_limits<double>::max());
    std::vector<unsigned> degree(n);
    std::vector<Quad>     fans(n);
    const auto            point = [&](size_t i) { return Vec(points[ids[i]]); };
    for (size_t i = 0; i < ids.size(); i += 4) {
        const auto   cross = glm::cross(point(i + 2) - point(i), point(i + 3) - point(i + 1));
        const double area  = glm::length(cross);
        areas += area;
        squares += area * area;
        for (int j = 0; j < 4; ++j) {
            const auto v = ids[i + j];
            const auto d = glm::length(point(i + j) - point(i + (j + 1) % 4));
            edges += d;
            squared += d * d;
            shortest[v]  = std::min(shortest[v], d);
            const auto k = degree[v]++;
            if (k < 4) {
                fans[v][k] = Index(i + j);
            }
        }
    }

    /*
     * Two opposing corners of a regular fan contribute half the
     * squared difference of their angles to intrinsic bending.
     */
    std::array<std::vector<Vec>, 4> gradients;
    for (auto& g : gradients) {
        g.resize(n);
    }
    auto& [edge, area, skew, turn] = gradients;
    const auto angle               = [&](Index corner) {
        const auto i = corner / 4 * 4, j = corner % 4;
        const Vec  a = point(i + (j + 1) % 4) - point(corner);
        const Vec  b = point(i + (j + 3) % 4) - point(corner);
        return std::atan2(glm::length(glm::cross(a, b)), glm::dot(a, b));
    };
    for (size_t i = 0; i < ids.size(); i += 4) {
        const auto   cross  = glm::cross(point(i + 2) - point(i), point(i + 3) - point(i + 1));
        const double size   = glm::length(cross);
        const Vec    normal = cross / size;
        for (int j = 0; j < 4; ++j) {
            const auto   a = ids[i + j], b = ids[i + (j + 1) % 4], d = ids[i + (j + 3) % 4];
            const Vec    u       = Vec(points[b]) - Vec(points[a]);
            const Vec    v       = Vec(points[d]) - Vec(points[a]);
            const double length  = glm::length(u);
            const Vec    stretch = (length - squared / edges) * u / length;
            edge[a] -= stretch;
            edge[b] += stretch;
            area[a] += (size - squares / areas) * glm::cross(u - v, normal);

            /*
             * Differentiate each angular residual in its local triangle.
             */
            const Vec  axis       = glm::normalize(glm::cross(u, v));
            const Vec  du         = glm::cross(u, axis) / glm::dot(u, u);
            const Vec  dv         = glm::cross(axis, v) / glm::dot(v, v);
            const auto accumulate = [&](std::vector<Vec>& g, double scale) {
                g[b] += scale * du;
                g[d] += scale * dv;
                g[a] -= scale * (du + dv);
            };
            const double theta = angle(Index(i + j));
            accumulate(skew, theta - std::numbers::pi / 2);
            if (degree[a] == 4) {
                for (auto k : fans[a]) {
                    const auto right = ids[k / 4 * 4 + (k + 1) % 4];
                    const auto left  = ids[k / 4 * 4 + (k + 3) % 4];
                    if (b != left && d != right && k != i + j) {
                        accumulate(turn, theta - angle(k));
                        break;
                    }
                }
            }
        }
    }

    /*
     * Project onto the four linearized bounds in local edge units.
     * This keeps very short edges from dominating the angular updates.
     * A small margin absorbs second-order error in finite steps.
     */
    double                energy = 0;
    std::array<double, 4> norm{};
    for (size_t i = 0; i < n; ++i) {
        const double bound = .13 * shortest[i];
        if (glm::length(move[i]) > bound) {
            move[i] *= bound / glm::length(move[i]);
        }
        energy += glm::dot(move[i], move[i]) / (shortest[i] * shortest[i]);
        for (int j = 0; j < 4; ++j) {
            const auto& g = gradients[j][i];
            norm[j] += glm::dot(g, g) * shortest[i] * shortest[i];
        }
    }
    for (int sweep = 0; sweep < 4; ++sweep) {
        for (int j = 0; j < 4; ++j) {
            if (!(norm[j] > 0)) {
                continue;
            }
            const auto& g          = gradients[j];
            double      projection = .095 * std::sqrt(energy * norm[j]);
            for (size_t i = 0; i < n; ++i) {
                projection += glm::dot(move[i], g[i]);
            }
            if (projection > 0) {
                const double step = projection / norm[j];
                for (size_t i = 0; i < n; ++i) {
                    move[i] -= step * g[i] * shortest[i] * shortest[i];
                }
            }
        }
    }
}

/**
 * @brief Tests each float corner and the longest side against the initial layout.
 * @param points Candidate coordinates.
 * @param q Four validated, cyclic vertex indices.
 * @param limits Original bounds before moving any point.
 * @return Whether the proposal retains the worst cell quality.
 */
bool Admissible(std::span<const glm::vec3> points, const Index* q, const QuadReport& limits) {
    const auto point    = [&](int j) { return Vec(points[q[j % 4]]); };
    const auto normal   = glm::normalize(glm::cross(point(2) - point(0), point(3) - point(1)));
    double     shortest = std::numeric_limits<double>::max(), longest = 0;
    for (int j = 0; j < 4; ++j) {
        const Vec    u = point(j + 1) - point(j), v = point(j + 3) - point(j);
        const double length = glm::length(u);
        const auto   sine   = glm::dot(normal, glm::cross(u, v)) / (length * glm::length(v));
        if (!(sine >= limits.min_jacobian_)) {
            return false;
        }
        shortest = std::min(shortest, length);
        longest  = std::max(longest, length);
    }
    return longest / shortest <= limits.max_aspect_;
}

/**
 * @brief Retracts the corners of individual failing cells to their certified positions.
 * @param original Unreduced input used for per-shell volume correction.
 * @param start Current accepted positions.
 * @param report Worst permitted cell distortion.
 * @param trial Candidate with new coordinates and unchanged topology.
 * @param hits Scratch marker per face for local contact rollback.
 * @return Whether the candidate is ready for a complete audit.
 */
bool RetractCells(
    const Field&               original,
    std::span<const glm::vec3> start,
    const QuadReport&          report,
    Soup&                      trial,
    std::span<unsigned char>   hits) {
    auto                       points = trial.Vertices().View();
    const auto                 ids    = trial.FacesIndices().View();
    std::vector<unsigned char> locked(start.size());
    const auto                 retract = [&](const Index* q) {
        for (int j = 0; j < 4; ++j) {
            locked[q[j]] = 1;
            points[q[j]] = start[q[j]];
        }
    };

    /*
     * A clamped cell affects its neighbors. Refuse an unsettled patch
     * and let the caller shorten the global step instead.
     */
    constexpr int kAttempts = 6;
    for (int retry = 0; retry < kAttempts; ++retry) {
        if (!RestoreShellVolumes(original, trial, locked)) {
            return false;
        }
        bool valid = true;
        for (size_t i = 0; i < ids.size(); i += 4) {
            const auto q = ids.data() + i;
            if (!Admissible(points, q, report)) {
                retract(q);
                valid = false;
            }
        }
        if (!valid) {
            continue;
        }
        std::fill(hits.begin(), hits.end(), 0);
        if (MarkQuadContacts(points, ids, hits, true) && MarkQuadContacts(points, ids, hits)) {
            return true;
        }
        for (size_t i = 0; i < hits.size(); ++i) {
            if (hits[i]) {
                retract(ids.data() + 4 * i);
            }
        }
    }
    return false;
}

}

/**
 * @brief Improves both directed distances while retaining every edge and corner.
 * @param original Unreduced triangle mesh.
 * @param source Closest-point index of the original.
 * @param mesh Audited, privately owned layout replaced only on improvement.
 * @param report Quality of the supplied layout, updated with the accepted placement.
 * @param rms Area-weighted two-sided error, or zero to measure it on demand.
 * @param volumeLimit Maximum permitted relative volume drift per component.
 * @return Whether a better audited placement was found.
 */
bool RefineShape(
    const Field&             original,
    const TriangleProjector& source,
    Soup&                    mesh,
    QuadReport&              report,
    double                   rms,
    double                   volumeLimit) {
    const auto peak = std::max(report.source_error_, report.result_error_);
    if (!(peak > 1.e-7 * report.scale_)) {
        return false;
    }
    const auto       start = std::as_const(mesh).Vertices().View();
    std::vector<Vec> move(start.size());
    if (!Corrections(original, source, mesh, peak, move)) {
        return false;
    }
    Constrain(mesh, move);
    const LayoutQuality quality(mesh, report);
    Soup                trial(mesh);
    trial.SetVerticesNormal(nullptr, 0);
    trial.SetFacesNormal(nullptr, 0);
    auto                        points = trial.Vertices().View();
    std::vector<unsigned char>  hits(mesh.FacesCount());
    std::optional<SurfaceError> reference;
    for (double step : {.5, .28, .14, .06}) {
        for (size_t i = 0; i < points.size(); ++i) {
            points[i] = glm::vec3(Vec(start[i]) + step * move[i]);
        }
        if (!RetractCells(original, start, report, trial, hits)) {
            continue;
        }
        QuadReport cells;
        if (!MeasureCells(trial, cells) || !quality.Allows(trial, cells)) {
            continue;
        }

        /*
         * Audit the float positions with the true output triangulation.
         * A diagonal change can alter the surface inside a nonplanar cell.
         */
        QuadReport next;
        next.scale_           = report.scale_;
        next.face_limit_      = report.face_limit_;
        next.estimated_faces_ = report.estimated_faces_;
        next.automatic_       = report.automatic_;
        next.max_error_       = report.max_error_;
        if (rms == 0) {
            QuadReport baseline = next;
            if (!Audit(original, source, mesh, true, volumeLimit, baseline, &rms)) {
                return false;
            }
        }
        double candidate = 0;
        if (Audit(
                original,
                source,
                trial,
                true,
                std::min(volumeLimit, std::max(1.e-6, report.volume_error_)),
                next,
                &candidate) &&
            candidate < rms && next.source_error_ <= report.source_error_ &&
            next.result_error_ <= report.result_error_ &&
            std::max(next.source_error_, next.result_error_) < peak) {
            /*
             * A lower error at vertices and midpoints can hide a new peak
             * between them. Reuse the dense baseline across shorter steps.
             */
            if (!reference) {
                reference = MeasureDense(original, source, mesh);
            }
            const auto dense = MeasureDense(original, source, trial);
            if (!reference || !dense ||
                !(dense->source_ <= reference->source_ && dense->result_ <= reference->result_ &&
                  dense->rms_ <= reference->rms_ &&
                  std::max(dense->source_, dense->result_) <= report.max_error_)) {
                continue;
            }
            mesh   = std::move(trial);
            report = next;
            return true;
        }
    }
    return false;
}
}
