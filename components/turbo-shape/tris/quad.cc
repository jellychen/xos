/**
 * @file quad.cc
 * @brief Builds a quadrilateral surface from a triangle mesh and publishes complete results.
 */

#include "quad.h"

#include "quad-atlas.h"
#include "quad-audit.h"
#include "quad-balance.h"
#include "quad-fit.h"
#include "quad-refine.h"
#include "quad-resample.h"

#include "base/parallel/parallel.h"
#include "soup/packed-contact.h"
#include "surface/algorithms/decimation.h"
#include "surface/manifold/builder.h"
#include "surface/topology-exception.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <numeric>
#include <stdexcept>
#include <utility>

#include <glm/geometric.hpp>

namespace XOS::TS {
namespace {
using Detail::Grid::Field;

/**
 * @brief Reduces the triangle graph before assigning integer lengths to the grid patches.
 * @param field Oriented triangles and positions replaced only after successful decimation.
 * @param limit Target number of retained vertices.
 * @param aspect Upper aspect ratio used to constrain simplification.
 * @param guard Reject geometric crossings during aggressive simplification.
 * @return True if the reduced graph contains nonempty triangles.
 */
bool Coarsen(Field& field, size_t limit, unsigned aspect, bool guard) {
    Surface::Mesh              mesh;
    Surface::Manifold::Builder builder(&mesh);
    builder.BeginSurface();
    for (const auto& p : field.points_) {
        builder.AddVertex(p.x, p.y, p.z);
    }
    const auto& ids = field.corners_;
    for (size_t i = 0; i < ids.size(); i += 3) {
        builder.AddTriangle(
            Surface::Vertex(ids[i]), Surface::Vertex(ids[i + 1]), Surface::Vertex(ids[i + 2]));
    }
    builder.EndSurface(true);
    if (mesh.FacesCount() != ids.size() / 3) {
        return false;
    }
    /*
     * The decimator can move a feature endpoint along an edge. Excluding
     * protected vertices entirely keeps corners and open contours exact.
     */
    auto selected = mesh.AddVertexProperty<bool>("v:selected", true);
    for (auto key : field.constraints_) {
        selected.Set(Surface::Vertex(uint32_t(key)), false);
        selected.Set(Surface::Vertex(uint32_t(key >> 32)), false);
    }
    auto   sourceIndex = mesh.AddVertexProperty<uint32_t>("v:quad-source");
    size_t free        = 0;
    for (auto v : mesh.Vertices()) {
        sourceIndex.Set(v, v.Index());
        free += selected[v];
    }
    if (!free) {
        return false;
    }
    if (guard) {
        Surface::Detail::DecimateEmbedded(mesh, unsigned(limit), aspect, 10);
    } else {
        Surface::Decimate(mesh, unsigned(limit), aspect, 0, 10, 0);
    }
    if (!mesh.FacesCount()) {
        return false;
    }

    Field reduced;
    reduced.sharp_cosine_ = field.sharp_cosine_;
    reduced.points_.reserve(mesh.VerticesSize());
    reduced.corners_.reserve(3 * mesh.FacesCount());
    std::vector<uint32_t> remap(field.points_.size(), UINT32_MAX);
    for (const auto v : mesh.Vertices()) {
        remap[sourceIndex[v]] = v.Index();
        const auto& p         = mesh.GetPosition(v);
        reduced.points_.emplace_back(p[0], p[1], p[2]);
    }

    /*
     * A protected edge can become nearly coplanar after simplification.
     * Carry its original identity through vertex compaction so the new
     * dihedral angle cannot erase the constraint.
     */
    reduced.guides_.reserve(field.constraints_.size());
    for (auto key : field.constraints_) {
        const auto a = remap[uint32_t(key >> 32)], b = remap[uint32_t(key)];
        if (a == UINT32_MAX || b == UINT32_MAX) {
            return false;
        }
        reduced.guides_.push_back({a, b});
    }
    for (const auto f : mesh.Faces()) {
        for (const auto v : mesh.Vertices(f)) {
            reduced.corners_.push_back(v.Index());
        }
    }
    field = std::move(reduced);
    return true;
}

/**
 * @brief Builds an all-quad candidate without altering the raw layout to satisfy a hard budget.
 * @param input Prepared source mesh.
 * @param options Requested sampling density and independent publication limits.
 * @param report Records budget and topology failures even when no soup can be built.
 * @return Unpublished mesh ready for a full embeddedness audit, or null.
 */
std::shared_ptr<Soup>
AtlasCandidate(const Field& input, const QuadOptions& options, QuadReport& report) {
    using Detail::Grid::Atlas;
    using Detail::Grid::Index;
    using Detail::Grid::Vec;
    const auto target = *options.atlas_triangles_;
    report.status_    = QuadStatus::TOPOLOGY;
    std::vector<glm::vec3> points;
    std::vector<Index>     indices;
    const auto             append = [&](const Atlas& grid) {
        std::vector<Vec>                sampled;
        std::vector<std::vector<Index>> faces;
        if (!grid.Extract(sampled, faces) || sampled.size() >= UINT32_MAX - points.size()) {
            return false;
        }
        report.faces_ += faces.size();
        if (report.faces_ >= UINT32_MAX / 4 ||
            (options.max_faces_ && report.faces_ > *options.max_faces_)) {
            report.status_ = QuadStatus::BUDGET;
            return false;
        }
        const auto base = Index(points.size());
        for (const auto& face : faces) {
            if (face.size() != 4) {
                return false;
            }
            for (auto v : face) {
                if (v >= sampled.size()) {
                    return false;
                }
                indices.push_back(v + base);
            }
        }
        points.insert(points.end(), sampled.begin(), sampled.end());
        return true;
    };
    if (!Atlas::Solve(input, target, append) || indices.empty()) {
        return {};
    }
    auto result =
        std::make_shared<Soup>(points.size(), 0, 0, 0, 0, indices.size(), 0, report.faces_, 0);
    std::copy(points.begin(), points.end(), result->Vertices().View().begin());
    std::copy(indices.begin(), indices.end(), result->FacesIndices().View().begin());
    auto counts = result->FacesVerticesCount().View();
    std::fill(counts.begin(), counts.end(), 4u);
    return result;
}
}

/**
 * @brief Holds shared ownership of the input across conversions.
 * @param tris Triangle geometry to remesh.
 * @throws std::runtime_error If the input is null.
 */
TrisQuad::TrisQuad(std::shared_ptr<Tris> tris) : tris_(std::move(tris)) {
    if (!tris_) {
        throw std::runtime_error("Missing triangle input");
    }
}

/**
 * @brief Constructs the grid in temporary storage before publishing the output.
 * @param targetFaces Maximum output quad count.
 * @param preserveSharp Whether to lock crease directions.
 * @param preserveBoundary Whether to constrain open boundaries.
 * @param adaptiveScale Whether to shorten the local grid interval near changes of normal.
 * @param minimumCostFlow Whether to minimize total grid distortion during integer assignment.
 * @return True if a complete quadrilateral surface was produced.
 */
bool TrisQuad::Convert(
    int  targetFaces,
    bool preserveSharp,
    bool preserveBoundary,
    bool adaptiveScale,
    bool minimumCostFlow) {
    return Build(
        QuadOptions{
            .max_faces_         = size_t(std::max(0, targetFaces)),
            .preserve_sharp_    = preserveSharp,
            .preserve_boundary_ = preserveBoundary,
            .adaptive_scale_    = adaptiveScale,
            .minimum_cost_flow_ = minimumCostFlow},
        false);
}

/**
 * @brief Refits a previously generated or imported solid with all edges held in place
 * topologically.
 * @param layout Validated before fitting. Its attributes and positions are borrowed.
 * @param maxDeviation Absolute sampled error tolerance in input units.
 * @param maxVolumeError Maximum relative drift per connected shell.
 * @return Whether a complete fixed-connectivity mesh passed the audit.
 */
bool TrisQuad::Refit(const Soup& layout, double maxDeviation, double maxVolumeError) {
    /*
     * The caller can pass the previous result by reference. Hold it
     * across Build, which clears the previously published pointer.
     */
    const auto retained = soup_;
    return Build(
        QuadOptions{
            .max_faces_        = layout.FacesCount(),
            .max_deviation_    = maxDeviation,
            .max_volume_error_ = maxVolumeError,
            .preserve_sharp_   = false},
        true,
        &layout);
}

/**
 * @brief Stages a constrained lattice and validates its final single-precision geometry.
 * @param options Resolution, feature protection and bidirectional error bound.
 * @param closed Reject every open boundary in solid mode.
 * @param layout Optional externally specified quad connectivity.
 * @param preview Optional owner of a private audited layout at this sampling density.
 * @return True when all stages succeeded and the output was published.
 */
bool TrisQuad::Build(
    const QuadOptions& options,
    bool               closed,
    const Soup*        layout,
    QuadPreview*       preview) {
    soup_.reset();
    report_                            = {};
    report_.status_                    = QuadStatus::INVALID_INPUT;
    const auto&               vertices = tris_->Vertices();
    std::span<const uint32_t> indices  = tris_->Indices();
    size_t                    limit    = options.max_faces_.value_or(1);
    report_.automatic_                 = !options.max_faces_;
    if (!limit || limit >= UINT32_MAX / 4 || vertices.empty() || vertices.size() >= UINT32_MAX ||
        indices.size() >= UINT32_MAX || !(options.sharp_angle_ > 0 && options.sharp_angle_ < 180) ||
        !(options.max_deviation_ >= 0 && std::isfinite(options.max_deviation_)) ||
        !(options.max_volume_error_ >= 0 && options.max_volume_error_ < 1) ||
        !tris_->IsManifold(closed)) {
        return false;
    }
    Field original;
    original.points_.assign(vertices.begin(), vertices.end());
    if (indices.empty()) {
        original.corners_.resize(vertices.size());
        std::iota(original.corners_.begin(), original.corners_.end(), 0u);
        indices = original.corners_;
    } else {
        original.corners_.assign(indices.begin(), indices.end());
    }
    const auto prepare = [&](Field& mesh) {
        return mesh.Prepare(
            int(limit),
            options.preserve_sharp_,
            options.preserve_boundary_,
            options.adaptive_scale_);
    };
    original.guides_       = options.guides_;
    original.sharp_cosine_ = std::cos(options.sharp_angle_ * std::numbers::pi / 180);
    if (!prepare(original) || !Detail::EmbeddedPolygons(vertices, indices, 0)) {
        return false;
    }
    if (report_.automatic_) {
        limit               = options.preserve_triangles_ ? original.corners_.size()
                                                          : original.Estimate(options.max_deviation_);
        const double factor = 1. / std::sqrt(double(limit));
        for (auto& h : original.spacing_) {
            h *= factor;
        }
    }
    report_.estimated_faces_ = report_.face_limit_ = limit;
    const Detail::TriangleProjector source(vertices, indices);
    report_.scale_ = glm::length(source.Extents().high_ - source.Extents().low_);
    report_.max_error_ =
        options.max_deviation_ > 0
            ? options.max_deviation_
            : std::min(
                  .065 * report_.scale_,
                  .7 * std::accumulate(original.spacing_.begin(), original.spacing_.end(), 0.) /
                      original.spacing_.size());

    if (layout) {
        soup_ = Detail::Grid::RefitLayout(
            vertices, original, source, *layout, options.max_volume_error_, report_);
        return bool(soup_);
    }

    /*
     * Keep reference-grid failures visible. Other conversions can choose
     * a different layout, but a published atlas must retain its own rings.
     */
    if (options.atlas_triangles_) {
        const auto target = *options.atlas_triangles_;
        if (!target || target >= UINT32_MAX / 3 || options.preserve_triangles_ ||
            options.minimum_cost_flow_) {
            return false;
        }

        /*
         * Only density and source geometry drive the organic solve. Preserve the
         * original per-island budget failure if a smaller limit could stop it early.
         * Recheck every geometric and feature constraint on the candidate copy.
         */
        const bool reuse =
            preview && preview->Matches(*tris_, target) &&
            (!options.max_faces_ || preview->layout_->FacesCount() <= *options.max_faces_);
        auto candidate =
            reuse ? preview->layout_->MakeSnapshot() : AtlasCandidate(original, options, report_);
        if (!candidate) {
            return false;
        }
        if (report_.automatic_) {
            report_.face_limit_ = std::max(report_.face_limit_, candidate->FacesCount());
        }
        if (!Detail::Grid::Audit(
                original, source, *candidate, true, options.max_volume_error_, report_)) {
            return false;
        }
        if (preview && !reuse) {
            preview->Save(*tris_, target, *candidate);
        }
        soup_ = std::move(candidate);
        return true;
    }

    /*
     * The strict path retains a piecewise-affine correspondence to
     * every input triangle. It shares all final validation with the
     * regular layout and cannot exceed an explicit face limit.
     */
    bool       triedSubdivision = false;
    const auto preserve         = [&]() {
        if (triedSubdivision) {
            return false;
        }
        triedSubdivision      = true;
        const size_t required = original.corners_.size();
        QuadReport   attempt;
        attempt.scale_           = report_.scale_;
        attempt.max_error_       = report_.max_error_;
        attempt.automatic_       = report_.automatic_;
        attempt.estimated_faces_ = limit;
        attempt.face_limit_      = attempt.automatic_ ? std::max(limit, required) : limit;
        attempt.status_          = QuadStatus::BUDGET;
        if (required <= attempt.face_limit_ && required < UINT32_MAX / 4) {
            double bound    = 0;
            auto   result   = Detail::Grid::PreserveTriangles(original, bound);
            attempt.status_ = QuadStatus::DEVIATION;
            if (result && bound <= attempt.max_error_ &&
                Detail::Grid::Audit(
                    original, source, *result, true, options.max_volume_error_, attempt)) {
                attempt.surface_bound_ = bound;
                report_                = attempt;
                soup_                  = std::move(result);
                return true;
            }
        }
        if (options.preserve_triangles_) {
            report_ = attempt;
        }
        return false;
    };
    if (options.preserve_triangles_) {
        return preserve();
    }

    /*
     * Keep the full input for the final comparison. First try the exact
     * planar domains, then recover loops before considering simplification.
     */
    Field field;
    field.points_           = original.points_;
    field.corners_          = original.corners_;
    field.constraints_      = original.constraints_;
    field.guides_           = std::move(original.guides_);
    field.sharp_cosine_     = original.sharp_cosine_;
    field.spacing_          = std::move(original.spacing_);
    const bool canSubdivide = closed && (report_.automatic_ || original.corners_.size() <= limit);
    field.twin_             = canSubdivide ? original.twin_ : std::move(original.twin_);
    field.fixed_            = std::move(original.fixed_);
    field.normals_          = std::move(original.normals_);
    if (field.RemoveStars() && !prepare(field)) {
        return false;
    }
    const bool reducedLayout = closed && !report_.automatic_ && !options.preserve_sharp_ &&
                               !options.minimum_cost_flow_ && field.normals_.size() > 2 * limit;
    const auto publish = [&](const Field&                        domain,
                             std::span<const Detail::Grid::Quad> patches,
                             bool                                regular,
                             bool                                native = false) {
        QuadReport   attempt;
        const size_t capacity    = report_.automatic_ ? std::max(limit, patches.size()) : limit;
        attempt.automatic_       = report_.automatic_;
        attempt.estimated_faces_ = limit;
        attempt.face_limit_      = capacity;
        attempt.scale_           = report_.scale_;
        attempt.max_error_       = report_.max_error_;
        attempt.status_          = QuadStatus::BUDGET;
        if (patches.empty() || patches.size() > capacity || capacity >= UINT32_MAX / 4) {
            if (report_.status_ == QuadStatus::INVALID_INPUT) {
                report_ = attempt;
            }
            return false;
        }
        auto result = Detail::Grid::Resample(
            source,
            domain,
            patches,
            options.preserve_sharp_,
            options.preserve_boundary_,
            regular,
            native ? patches.size() : capacity,
            reducedLayout ? std::span<const glm::vec3>(vertices) : std::span<const glm::vec3>(),
            native && !regular);
        attempt.status_ = QuadStatus::DISTORTION;
        if (!result || result->FacesCount() > capacity ||
            !Detail::Grid::Audit(
                original, source, *result, closed, options.max_volume_error_, attempt)) {
            report_ = attempt;
            return false;
        }
        /*
         * Keep the audited shape unless both directed distances and every
         * component's volume limit survive a denser flow around the poles.
         * A regular or guided lattice must retain its original edge graph.
         */
        if (reducedLayout && !regular && original.constraints_.empty() && !native &&
            options.guides_.empty() && attempt.irregular_vertices_) {
            auto alternate = Detail::Grid::Reflow(vertices, source, *result);
            if (alternate) {
                QuadReport candidate;
                candidate.scale_           = attempt.scale_;
                candidate.estimated_faces_ = attempt.estimated_faces_;
                candidate.face_limit_      = attempt.face_limit_;
                candidate.max_error_       = attempt.max_error_;
                if (Detail::Grid::Audit(
                        original,
                        source,
                        *alternate,
                        closed,
                        options.max_volume_error_,
                        candidate) &&
                    candidate.faces_ == attempt.faces_ &&
                    candidate.source_error_ <= attempt.source_error_ &&
                    candidate.result_error_ <= attempt.result_error_ &&
                    candidate.volume_error_ <= attempt.volume_error_ &&
                    candidate.irregular_vertices_ < attempt.irregular_vertices_ &&
                    candidate.edge_cv_ <= attempt.edge_cv_ &&
                    candidate.area_cv_ <= attempt.area_cv_ &&
                    candidate.min_jacobian_ >= attempt.min_jacobian_) {
                    result  = std::move(alternate);
                    attempt = candidate;
                }
            }
        }
        report_ = attempt;
        soup_   = std::move(result);
        return true;
    };

    const bool periodic =
        field.constraints_.empty() && field.normals_.size() == 2 * field.points_.size();

    /*
     * First finish the existing layout. Compare against that completed
     * version when the input has no recoverable regular grid.
     */
    const auto finishScan = [&]() {
        if (!reducedLayout || !original.constraints_.empty() || report_.surface_bound_ ||
            !options.guides_.empty()) {
            return bool(soup_);
        }
        const auto refine = [&]() {
            if (soup_ && options.refine_shape_) {
                (void)Detail::Grid::RefineShape(
                    original, source, *soup_, report_, 0., options.max_volume_error_);
            }
        };
        refine();
        if (!periodic || (soup_ && !report_.irregular_vertices_)) {
            return bool(soup_);
        }
        Field      domain;
        const auto cells =
            Detail::Grid::CoverGrid(field, limit, soup_ ? report_.edge_cv_ : 1., domain);
        if (cells.empty()) {
            return bool(soup_);
        }
        auto grid = Detail::Grid::Resample(
            source, domain, cells, false, true, false, cells.size(), vertices);
        if (!grid || !Detail::Grid::BalanceLayout(*grid, .6, 64)) {
            return bool(soup_);
        }

        /*
         * Redistributing area can round a concavity. Lift the relaxed
         * vertices back to the actual scan before auditing both sides.
         */
        auto points = grid->Vertices().View();
        Base::ParallelFor(points.size(), 256, [&](size_t i) {
            points[i] = glm::vec3(source.Project(points[i]));
        });
        QuadReport next;
        next.scale_           = report_.scale_;
        next.estimated_faces_ = limit;
        next.face_limit_      = limit;
        next.max_error_       = report_.max_error_;
        std::vector<unsigned char> hits(grid->FacesCount());
        double                     rms = 0;
        if (!Detail::Grid::RestoreShellVolumes(original, *grid) ||
            !Detail::Grid::Audit(
                original, source, *grid, true, options.max_volume_error_, next, &rms) ||
            !Detail::MarkQuadContacts(points, grid->FacesIndices().View(), hits, true)) {
            return bool(soup_);
        }
        if (options.refine_shape_) {
            (void)Detail::Grid::RefineShape(
                original, source, *grid, next, rms, options.max_volume_error_);
        }
        if (!soup_ || Detail::Grid::PreferCover(original, source, *soup_, report_, *grid, next)) {
            soup_   = std::move(grid);
            report_ = next;
        }
        return bool(soup_);
    };
    auto patches = field.Rectangles();
    if (!patches.empty() && publish(field, patches, true)) {
        return finishScan();
    }
    if (field.normals_.size() > 2 * limit) {
        Field domain;
        patches = Detail::Grid::RadialGrid(field, source, limit, domain);
        if (!patches.empty() && publish(domain, patches, true)) {
            return finishScan();
        }
    }
    if (report_.automatic_ || periodic || field.normals_.size() <= 2 * limit) {
        patches = field.Recover();
        if (periodic && patches.size() > limit) {
            Field      domain;
            const auto cells =
                Detail::Grid::PeriodicGrid(field, patches, source, limit, reducedLayout, domain);
            if (!cells.empty() && publish(domain, cells, true)) {
                return finishScan();
            }
        }
        if (!patches.empty()) {
            const auto drift = [](const QuadReport& r) {
                return std::max(
                    {r.source_error_ / r.scale_,
                     r.result_error_ / r.scale_,
                     .25 * r.volume_error_});
            };
            const bool relaxed = publish(field, patches, false);
            if (relaxed && (!closed || drift(report_) <= .0025)) {
                return finishScan();
            }
            /*
             * Retest the unsmoothed lattice before accepting shrinkage.
             * Keeping the input vertices often reproduces curved and
             * folded surfaces much better without changing the layout.
             */
            const auto previous = report_;
            auto       saved    = std::move(soup_);
            const bool native   = publish(field, patches, true, closed);
            if (relaxed &&
                (!native || drift(report_) >= drift(previous) || report_.min_jacobian_ < .18 ||
                 report_.edge_cv_ > previous.edge_cv_ + .12)) {
                report_ = previous;
                soup_   = std::move(saved);
            }
            if (soup_) {
                if (canSubdivide && drift(report_) > .0025) {
                    const auto layout = report_;
                    auto       smooth = std::move(soup_);
                    if (!preserve() || report_.min_jacobian_ < .16 ||
                        (drift(layout) < .005 && report_.edge_cv_ > layout.edge_cv_ + .16)) {
                        report_ = layout;
                        soup_   = std::move(smooth);
                    }
                }
                return finishScan();
            }
            if (canSubdivide && preserve()) {
                return finishScan();
            }
        }
    }

    /*
     * General unstructured input uses transported frames, integer matching
     * and conforming transitions at singularities. Never publish a partial
     * shell if the reduced topology cannot accommodate the budget.
     */
    const auto extract = [&](Field& candidate, bool simplify = false) {
        const auto removed = candidate.Optimize(simplify);
        if (simplify && !removed) {
            return false;
        }
        const auto cells = candidate.Extract(options.minimum_cost_flow_, reducedLayout ? limit : 0);
        return publish(candidate, cells, false) ||
               ((report_.automatic_ || cells.size() <= limit) && publish(candidate, cells, true));
    };
    /*
     * Irregular scans may have no complete pairing. If both placements
     * fail, retry on the original triangles with the same solid audit.
     * Keep rejected candidates private even when the fallback fails.
     */
    const auto finish = [&]() { return canSubdivide && preserve(); };
    if (report_.automatic_ || field.normals_.size() <= 2 * limit) {
        if (field.normals_.size() <= limit / 3) {
            return extract(field) || finish();
        }
        Field trial = field;
        if (extract(trial)) {
            return true;
        }
    }
    /*
     * Each retained vertex accounts for roughly two triangles on a
     * closed shell. Paired triangles cost two quads each, singletons
     * cost three. Reserve room for about 14 percent singletons.
     */
    constexpr double kRetainedVertexFraction = .234;
    const size_t     coarse                  = std::max<size_t>(
        6,
        reducedLayout ? size_t(std::round(kRetainedVertexFraction * limit)) : (2 * limit) / 9 + 2);
    /*
     * Complete cross sections give two uninterrupted families of tracks.
     * Compare against the fitted mesh at the same budget, retaining the
     * original if changing the chart would sacrifice the measured shape.
     */
    const auto considerProfile = [&]() {
        if (!reducedLayout || !field.constraints_.empty() || !options.guides_.empty() ||
            field.normals_.size() + 4 != 2 * field.points_.size()) {
            return;
        }
        for (double density : {1.2, 1.}) {
            Field      domain;
            const auto cells = Detail::Grid::ProfileGrid(field, source, limit, density, domain);
            if (cells.empty()) {
                break;
            }
            const auto previous = report_;
            auto       saved    = std::move(soup_);
            const auto peak     = [](const QuadReport& r) {
                return std::max(r.source_error_, r.result_error_);
            };
            if (!publish(domain, cells, false, true) || report_.min_jacobian_ < .18 ||
                (saved && (peak(report_) > peak(previous) ||
                           report_.volume_error_ > std::max(1.e-6, previous.volume_error_) ||
                           report_.irregular_vertices_ > previous.irregular_vertices_ ||
                           report_.edge_cv_ > previous.edge_cv_ + .05))) {
                soup_   = std::move(saved);
                report_ = previous;
            }
        }
    };
    /*
     * Unequal section widths prevent pairing into a regular lattice.
     * Keep the previous mesh if the fitted contours lose more detail.
     */
    const auto considerContours = [&]() {
        if (!periodic || !reducedLayout || !options.guides_.empty()) {
            return;
        }
        Field      domain;
        const auto cells = Detail::Grid::ContourGrid(field, source, limit, domain);
        if (cells.empty()) {
            return;
        }
        const auto previous = report_;
        auto       saved    = std::move(soup_);
        if (!publish(domain, cells, true, true) ||
            (saved && (std::max(report_.source_error_, report_.result_error_) >
                           std::max(previous.source_error_, previous.result_error_) ||
                       report_.volume_error_ > std::max(.02, previous.volume_error_) ||
                       report_.min_jacobian_ < .2))) {
            soup_   = std::move(saved);
            report_ = previous;
        }
    };

    /*
     * Strong reduction can leave clusters of poles even after pairwise
     * rotations. Only compare strip candidates on unconstrained results
     * with frequent interruptions. Avoid extra work on regular charts.
     */
    const auto finishReduced = [&]() {
        considerContours();
        considerProfile();
        if (!soup_ || !reducedLayout || !options.guides_.empty() ||
            !original.constraints_.empty() || report_.faces_ < 256 ||
            report_.irregular_vertices_ * 10 <= report_.faces_) {
            return;
        }
        auto aligned = Detail::Grid::Reflow(vertices, source, *soup_, true);
        if (!aligned) {
            return;
        }
        QuadReport candidate;
        candidate.scale_           = report_.scale_;
        candidate.estimated_faces_ = report_.estimated_faces_;
        candidate.face_limit_      = report_.face_limit_;
        candidate.max_error_       = report_.max_error_;
        if (Detail::Grid::Audit(
                original, source, *aligned, true, options.max_volume_error_, candidate) &&
            candidate.faces_ == report_.faces_ &&
            candidate.irregular_vertices_ < report_.irregular_vertices_ &&
            candidate.source_error_ <= report_.source_error_ &&
            candidate.result_error_ <= report_.result_error_ &&
            candidate.volume_error_ <= report_.volume_error_ &&
            candidate.min_jacobian_ >= .99 * report_.min_jacobian_ &&
            candidate.edge_cv_ <= report_.edge_cv_ + .03 &&
            candidate.area_cv_ <= report_.area_cv_ + .05) {
            soup_   = std::move(aligned);
            report_ = candidate;
        }
    };
    if (field.points_.size() <= coarse) {
        return extract(field) || finish();
    }
    try {
        /*
         * Scans first retain more vertices around narrow details.
         * A tighter aspect ratio and a smaller coarse graph leave
         * more room for unmatched triangles if this attempt fails.
         * Ordinary meshes retain the original order of passes.
         */
        const auto aspects = reducedLayout ? std::array{8u, 4u} : std::array{4u, 8u};
        for (const auto aspect : aspects) {
            const auto count = reducedLayout && aspect == 4
                                   ? std::max<size_t>(6, size_t(std::round(.224 * limit)))
                                   : coarse;
            Field      reduced;
            reduced.points_       = field.points_;
            reduced.corners_      = field.corners_;
            reduced.constraints_  = field.constraints_;
            reduced.sharp_cosine_ = field.sharp_cosine_;
            if (!Coarsen(reduced, count, aspect, reducedLayout)) {
                if (reducedLayout && aspect == 8) {
                    continue;
                }
                break;
            }
            if (!prepare(reduced)) {
                continue;
            }
            const bool compare =
                options.simplify_singularities_ && reducedLayout && original.constraints_.empty();
            Field alternate;
            if (compare) {
                alternate = reduced;
            }
            const bool accepted = extract(reduced);
            if (accepted) {
                finishReduced();
            }
            if (!compare) {
                if (accepted) {
                    return finishScan();
                }
                continue;
            }

            /*
             * Fewer field defects alone cannot predict the final valences.
             * Compare the actual grids at equal face count after projection.
             */
            const auto saved  = std::move(soup_);
            const auto before = report_;
            if (extract(alternate, true)) {
                finishReduced();
                if (!saved ||
                    (report_.faces_ == before.faces_ &&
                     report_.source_error_ <= before.source_error_ &&
                     report_.result_error_ <= before.result_error_ &&
                     report_.volume_error_ <= std::max(1.e-6, before.volume_error_) &&
                     report_.irregular_vertices_ < before.irregular_vertices_ &&
                     Detail::Grid::LayoutQuality(*saved, before).Allows(*soup_, report_))) {
                    return finishScan();
                }
            }
            if (saved) {
                soup_   = saved;
                report_ = before;
                return finishScan();
            }
        }
    } catch (const Surface::TopologyException&) {
        report_.status_ = QuadStatus::TOPOLOGY;
    }
    considerContours();
    considerProfile();
    if (finishScan()) {
        return true;
    }
    if (report_.status_ == QuadStatus::INVALID_INPUT) {
        report_.status_ = QuadStatus::BUDGET;
    }
    return finish();
}

/**
 * @brief Retrieves the last completed conversion.
 * @return Shared output, or null before a successful conversion.
 */
std::shared_ptr<Soup> TrisQuad::GetSoup() const {
    return soup_;
}
}
