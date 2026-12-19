/**
 * @file quad-fit.cc
 * @brief Matches a fixed edge layout to fine input features with two-sided distances.
 */

#include "quad-fit.h"

#include "quad-balance.h"
#include "quad-refine.h"
#include "quad-routing.h"
#include "base/parallel/parallel.h"
#include "soup/packed-contact.h"
#include "soup/tess/triangulator.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace XOS::TS::Detail::Grid {
/**
 * @brief Distributes scan residuals among the three vertices of the nearest triangle.
 * @param samples Original source samples.
 * @param radius Reference length for scale-independent weights.
 * @param fixed Optional fixed-vertex mask.
 * @param verts Current layout positions.
 * @param triangles Current triangulation of the layout.
 * @param focus Emphasize large errors near missing protrusions.
 * @param targets Per-vertex sums of weighted corrections.
 * @param weights Corresponding sums of weights.
 */
void AccumulateResiduals(
    std::span<const glm::vec3>     samples,
    double                         radius,
    std::span<const unsigned char> fixed,
    std::span<const glm::vec3>     verts,
    std::span<const Index>         triangles,
    bool                           focus,
    std::vector<Vec>&              targets,
    std::vector<double>&           weights) {
    const TriangleProjector target(verts, triangles);
    std::fill(targets.begin(), targets.end(), Vec(0));
    std::fill(weights.begin(), weights.end(), 0.);

    /*
     * Parallelize closest-point queries in bounded batches. Accumulate
     * barycentric weights in source order for identical serial results.
     */
    constexpr size_t                    kBatch = 16384;
    std::vector<std::pair<Vec, size_t>> projected(std::min(samples.size(), kBatch));
    for (size_t first = 0; first < samples.size(); first += kBatch) {
        const size_t count = std::min(kBatch, samples.size() - first);
        Base::ParallelFor(count, 256, [&](size_t i) {
            auto& [point, face] = projected[i];
            point               = target.Project(samples[first + i], &face);
        });
        for (size_t i = 0; i < count; ++i) {
            const Vec sample         = samples[first + i];
            const auto& [closest, f] = projected[i];
            const auto delta         = sample - closest;
            const auto [a, b, c]     = target.Face(f);
            const auto   n           = glm::cross(b - a, c - a);
            const double scale       = glm::dot(n, n);
            if (!(scale > 0)) {
                continue;
            }
            const double alpha     = glm::dot(glm::cross(b - closest, c - closest), n) / scale;
            const double beta      = glm::dot(glm::cross(c - closest, a - closest), n) / scale;
            const double factors[] = {alpha, beta, 1. - alpha - beta};
            const double squared   = glm::dot(delta, delta) / (radius * radius);
            const double energy    = focus ? std::pow(.07 + squared, 3.) : (.12 + squared) * 2.;
            for (int j = 0; j < 3; ++j) {
                const auto v = triangles[3 * f + j];
                if (!fixed.empty() && fixed[v]) {
                    continue;
                }
                const double w = std::clamp(factors[j], 0., 1.) * energy;
                targets[v] += w * delta;
                weights[v] += w;
            }
        }
    }
}

namespace {
/**
 * @brief Shortens steps touching a folded corner or a rapidly rotating cell normal.
 * @param previous Positions at the start of the iteration.
 * @param rings All four-sided cells of the layout.
 * @param points Trial positions replaced in place.
 * @return Whether the step can be used for another distance query.
 */
bool LimitStep(
    const std::vector<Vec>& previous,
    std::span<const Quad>   rings,
    std::vector<Vec>&       points) {
    constexpr int kRetries = 16;
    for (int retry = 0; retry < kRetries; ++retry) {
        bool safe = true;
        for (const auto& q : rings) {
            const auto normal = CellNormal(previous, q);
            const auto floor  = std::min(.35, .94 * CornerBound(previous, q, normal));
            if (CornerBound(points, q, normal) < floor ||
                !(glm::dot(normal, CellNormal(points, q)) >= .6)) {
                for (auto v : q) {
                    points[v] = retry < 6 ? .5 * (points[v] + previous[v]) : previous[v];
                }
                safe = false;
            }
        }
        if (safe) {
            return true;
        }
    }
    return false;
}
}

/**
 * @brief Fits a borrowed polygon layout to the original triangles, without editing either input.
 * @param samples Vertices on the full-resolution reference.
 * @param source Immutable nearest-point index of the reference.
 * @param layout Seed polygon connectivity and positions.
 * @return Candidate coordinates only. No geometric acceptance is implied.
 */
std::vector<glm::vec3> FitPositions(
    std::span<const glm::vec3> samples,
    const TriangleProjector&   source,
    const Soup&                layout) {
    if (!layout.Check() || !layout.FacesCount() || layout.VerticesCount() >= UINT32_MAX ||
        layout.FacesIndices().Count() >= UINT32_MAX) {
        return {};
    }
    Soup              work(layout);
    const auto        ids      = layout.FacesIndices().View();
    const auto        n        = layout.VerticesCount();
    auto              vertices = work.Vertices().View();
    std::vector<Vec>  points(vertices.begin(), vertices.end());
    std::vector<Quad> rings;
    rings.reserve(layout.FacesCount());

    /*
     * Keep the two directed incidences of each side. This keeps the
     * smoothing weights independent of face order on a closed surface.
     */
    std::vector<std::vector<Index>> links(n);
    size_t                          at     = 0;
    double                          length = 0;
    for (auto count : layout.FacesVerticesCount().View()) {
        if (count < 3 || count > ids.size() - at) {
            return {};
        }
        if (count == 4) {
            rings.push_back({ids[at], ids[at + 1], ids[at + 2], ids[at + 3]});
        }
        for (Index j = 0; j < count; ++j) {
            const auto a = ids[at + j], b = ids[at + (j + 1) % count];
            if (a >= n || b >= n) {
                return {};
            }
            links[a].push_back(b);
            links[b].push_back(a);
            length += glm::length(points[a] - points[b]);
        }
        at += count;
    }
    if (at != ids.size() || !(length > 0 && std::isfinite(length))) {
        return {};
    }
    length /= at;
    std::vector<double> limits(n), mass(n);
    for (size_t i = 0; i < n; ++i) {
        if (links[i].empty()) {
            return {};
        }
        for (auto b : links[i]) {
            limits[i] += glm::length(points[i] - points[b]);
        }
        limits[i] = .18 * std::clamp(limits[i] / double(links[i].size()), .35 * length, 2 * length);
    }

    /*
     * Pull against the actual source rather than a decimated proxy.
     * Each accepted float step may change a diagonal, so update the
     * nearest triangle index before distributing the next residuals.
     */
    std::vector<Vec>              previous(n), deltas(n), moves(n), blur(n);
    SoupTrianglesIndicesContainer triangles;
    constexpr int                 kPasses = 40;
    for (int pass = 0; pass < kPasses; ++pass) {
        if (!SoupTriangulator::PerformReadOnly(&work, &triangles, true)) {
            return {};
        }
        const auto& data = triangles.Indices();
        if (!data.Count() || data.Count() / 3 + 2 * layout.FacesCount() != ids.size()) {
            return {};
        }
        AccumulateResiduals(
            samples, length, {}, vertices, {data.Data(), data.Count()}, true, deltas, mass);
        previous = points;
        Base::ParallelFor(n, 256, [&](size_t i) {
            const auto delta =
                deltas[i] / (mass[i] + .16) + .22 * (source.Project(points[i]) - points[i]);
            moves[i] = delta * std::min(1., limits[i] / std::max(1.e-20, glm::length(delta)));
        });

        /*
         * Transport corrections along existing edges, keeping the original
         * valences and all face IDs. A small membrane term damps noise.
         */
        const auto mean = [&](const std::vector<Vec>& values, size_t i) {
            Vec sum(0);
            for (auto b : links[i]) {
                sum += values[b];
            }
            return sum / double(links[i].size());
        };
        for (int round = 0; round < 2; ++round) {
            for (size_t i = 0; i < n; ++i) {
                blur[i] = glm::mix(moves[i], mean(moves, i), .25);
            }
            moves.swap(blur);
        }
        for (size_t i = 0; i < n; ++i) {
            points[i] += moves[i] + .016 * (mean(previous, i) - previous[i]);
        }
        if (!LimitStep(previous, rings, points)) {
            return {};
        }
        for (size_t i = 0; i < n; ++i) {
            vertices[i] = glm::vec3(points[i]);
            points[i]   = vertices[i];
        }
    }
    return {vertices.begin(), vertices.end()};
}

/**
 * @brief Keeps the original topology and improves shape only on a complete solid.
 * @param samples Reference positions in the source index.
 * @param original Source triangles used to audit topology and orientation.
 * @param source Projection index of the input.
 * @param layout Fixed all-quad layout.
 * @param volumeLimit Per-shell relative volume bound.
 * @param report Budget, tolerance and quality diagnostics.
 * @return Verified copy with the same face stream, or null if neither placement qualifies.
 */
std::shared_ptr<Soup> RefitLayout(
    std::span<const glm::vec3> samples,
    const Field&               original,
    const TriangleProjector&   source,
    const Soup&                layout,
    double                     volumeLimit,
    QuadReport&                report) {
    report.status_    = QuadStatus::INVALID_INPUT;
    const auto counts = layout.FacesVerticesCount().View();
    if (!layout.Check() || layout.LooseEdgesIndices().Count() ||
        layout.FacesCount() != report.face_limit_ ||
        layout.FacesIndices().Count() != 4 * layout.FacesCount() ||
        std::any_of(counts.begin(), counts.end(), [](auto n) { return n != 4; })) {
        return {};
    }

    /*
     * Measure both directed errors even when the layout starts outside
     * the requested tolerance. Invalid topology is never a fitting seed.
     */
    QuadReport baseline = report;
    double     initial  = 0;
    baseline.max_error_ = std::numeric_limits<double>::max();
    if (!Audit(
            original,
            source,
            layout,
            true,
            std::numeric_limits<double>::max(),
            baseline,
            &initial)) {
        report.status_ = baseline.status_;
        return {};
    }
    const auto worst = [](const QuadReport& value) {
        return std::max(value.source_error_, value.result_error_);
    };
    std::vector<unsigned char> hits(layout.FacesCount());
    if (!MarkQuadContacts(layout.Vertices().View(), layout.FacesIndices().View(), hits, true)) {
        report.status_ = QuadStatus::TOPOLOGY;
        return {};
    }
    if (worst(baseline) > 1.e-7 * report.scale_) {
        auto candidate = std::make_shared<Soup>(layout);
        candidate->SetVerticesNormal(nullptr, 0);
        candidate->SetFacesNormal(nullptr, 0);
        auto                   points = candidate->Vertices().View();
        const auto             start  = layout.Vertices().View();
        const LayoutQuality    quality(layout, baseline);
        std::vector<glm::vec3> best;
        const QuadReport       limits     = report;
        double                 lowestPeak = worst(baseline);
        double                 lowestRms  = initial;

        /*
         * Apply the finer check to the completed fit as well as
         * the incremental refinement. Cache the input if a retry follows.
         */
        std::optional<SurfaceError> reference;
        const auto                  retainsShape = [&]() {
            if (!reference) {
                reference = MeasureDense(original, source, layout);
            }
            const auto next = MeasureDense(original, source, *candidate);
            return reference && next && next->source_ <= reference->source_ &&
                   next->result_ <= reference->result_ && next->rms_ <= reference->rms_ &&
                   std::max(next->source_, next->result_) <= limits.max_error_ &&
                   quality.Allows(*candidate, report);
        };
        const auto accept = [&](bool exact) {
            QuadReport cells;
            if (!MeasureCells(*candidate, cells) || !quality.Allows(*candidate, cells)) {
                return false;
            }
            QuadReport next = limits;
            double     rms  = 0;
            std::fill(hits.begin(), hits.end(), 0);
            if (Audit(original, source, *candidate, true, volumeLimit, next, &rms) &&
                rms <= lowestRms && worst(next) < lowestPeak &&
                next.source_error_ <= baseline.source_error_ &&
                next.result_error_ <= baseline.result_error_ &&
                (!exact || worst(next) <= 1.e-7 * report.scale_) &&
                next.volume_error_ <= std::max(1.e-6, baseline.volume_error_) &&
                MarkQuadContacts(points, candidate->FacesIndices().View(), hits, true)) {
                lowestPeak = worst(next);
                lowestRms  = rms;
                report     = next;
                best.assign(points.begin(), points.end());
                return true;
            }
            return false;
        };

        /*
         * The closest point on a plane can drift along a sharp corner.
         * Try a bijection to the original vertices when the counts match.
         * Only an exact surface match bypasses the continuous solve.
         */
        if (points.size() == samples.size()) {
            std::vector<unsigned char> used(samples.size());
            bool                       unique = true;
            for (Index i = 0; i < points.size(); ++i) {
                size_t     face     = 0;
                const Vec  v        = start[i];
                const auto closest  = source.Project(v, &face);
                const auto triangle = std::span(original.corners_).subspan(3 * face, 3);
                const auto index    = *std::ranges::min_element(triangle, {}, [&](Index j) {
                    const Vec d = original.points_[j] - closest;
                    return glm::dot(d, d);
                });
                if (used[index]) {
                    unique = false;
                    break;
                }
                used[index] = 1;
                points[i]   = samples[index];
            }
            if (unique && accept(true)) {
                if (retainsShape()) {
                    return candidate;
                }
                best.clear();
                report     = limits;
                lowestRms  = initial;
                lowestPeak = worst(baseline);
            }
        }

        auto fitted = FitPositions(samples, source, layout);
        if (!fitted.empty()) {
            std::copy(fitted.begin(), fitted.end(), points.begin());
            if (!RestoreShellVolumes(original, *candidate)) {
                std::copy(fitted.begin(), fitted.end(), candidate->Vertices().View().begin());
            }
            /*
             * Rank complete placements by peak distance without increasing
             * the RMS of the current best. A short line search also covers
             * ridges where a full displacement overshoots the reference.
             */
            const auto shorten = [&]() {
                for (int retry = 0; retry < 3; ++retry) {
                    for (size_t i = 0; i < points.size(); ++i) {
                        points[i] = glm::vec3(.5 * (Vec(points[i]) + Vec(start[i])));
                    }
                    if (accept(false)) {
                        break;
                    }
                }
            };
            if (!accept(false)) {
                fitted.assign(points.begin(), points.end());
                shorten();
                std::copy(fitted.begin(), fitted.end(), points.begin());
            }
            /*
             * Distribute area in the tangent plane. Stop if successive
             * corrections can no longer improve a verified placement.
             */
            unsigned stale = 0;
            for (auto rounds : {1u, 2u, 4u, 8u, 16u, 32u}) {
                if (!BalanceLayout(*candidate, baseline.min_jacobian_, rounds) ||
                    !RestoreShellVolumes(original, *candidate)) {
                    break;
                }
                if (accept(false)) {
                    stale = 0;
                } else if (!best.empty() && ++stale >= 2) {
                    break;
                }
            }
            if (best.empty()) {
                shorten();
            }
            if (!best.empty()) {
                std::copy(best.begin(), best.end(), points.begin());
                if (retainsShape()) {
                    const auto verified = report;
                    if (RefineShape(original, source, *candidate, report, lowestRms, volumeLimit) &&
                        !quality.Allows(*candidate, report)) {
                        std::copy(best.begin(), best.end(), candidate->Vertices().View().begin());
                        report = verified;
                    }
                    return candidate;
                }
            }
        }

        /*
         * Uniform shrinkage of an already regular layout needs only
         * a similarity correction. Keep the same independent tests.
         */
        if (baseline.volume_error_ > volumeLimit || worst(baseline) > report.max_error_) {
            std::copy(start.begin(), start.end(), points.begin());
            MatchSignedVolume(source, *candidate, .5);
            if (accept(false) && retainsShape()) {
                return candidate;
            }
        }
    }
    baseline.max_error_ = report.max_error_;
    report              = baseline;
    if (worst(report) > report.max_error_ || report.volume_error_ > volumeLimit) {
        report.status_ = QuadStatus::DEVIATION;
        return {};
    }
    auto result = std::make_shared<Soup>(layout);
    (void)RefineShape(original, source, *result, report, initial, volumeLimit);
    return result;
}
}
