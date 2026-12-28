/**
 * @file remesh-preview.cc
 * @brief Rebuild closed triangle surfaces and preserve polygon rings for comparison and editing.
 */
#include "remesh-preview.h"

#include "sculpt.h"
#include "sculpt-tiles.h"
#include "topology.h"
#include "world-geometry.h"
#include "components/nerion/scene/geometry.h"
#include "sculpter/sculpter.h"
#include "soup/soup.h"
#include "surface/mesh.h"
#include "tris/quad.h"

#include <algorithm>
#include <cmath>
#include <glm/matrix.hpp>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Store true polygon edges without allocating a second half-edge mesh.
 * @param cage Validated local geometry.
 * @param closed Closed oriented surfaces can emit each undirected edge exactly once.
 * @param stop Cancellation token checked between batches of faces.
 * @return An indexed line list or null when cancelled.
 */
std::shared_ptr<const Nerion::Geometry> Edges(
    const Cage& cage, bool closed, std::stop_token stop) {
    std::vector<Nerion::Vertex> positions(cage.points_.size());
    for (std::size_t i = 0; i < positions.size(); ++i) {
        if ((i & 4095) == 0 && stop.stop_requested()) {
            return {};
        }
        const auto& p          = cage.points_[i];
        positions[i].position_ = {p.x, p.y, p.z};
    }
    std::vector<std::uint32_t> indices;
    indices.reserve(cage.corners_.size() * (closed ? 1 : 2));
    for (std::size_t i = 1; i < cage.offsets_.size(); ++i) {
        if ((i & 4095) == 0 && stop.stop_requested()) {
            return {};
        }
        const auto ring = cage.Face(i - 1);
        auto       from = ring.back();
        for (const auto to : ring) {
            if (!closed || from < to) {
                indices.push_back(from);
                indices.push_back(to);
            }
            from = to;
        }
    }
    return std::make_shared<Nerion::Geometry>(
        Nerion::PrimitiveTopology::LINE_SEGMENTS, std::move(positions), std::move(indices));
}

/**
 * @brief Solve in world units while keeping mirrored instances right-handed.
 * @param source Immutable local mesh, already resolved at its displayed level.
 * @param settings Quad constraints. A zero limit leaves the optional budget unset.
 * @param stop Discard results of a solver that finished after cancellation.
 * @return Measured approximation and local quadrilateral mesh, or a rejection reason.
 */
Reconstruction Quadrangulate(
    const ProjectPart& source, const RemeshSettings& settings, std::stop_token stop) {
    Reconstruction result;
    result.status_ = TS::QuadStatus::INVALID_INPUT;
    auto part      = source;
    part.world_[3] = glm::vec4(0, 0, 0, 1);
    if (glm::determinant(part.world_) < 0) {
        for (int axis = 0; axis < 3; ++axis) {
            part.world_[axis].x *= -1.f;
        }
    }
    Cage world;
    if (settings.limit_ < 0 || settings.angle_ <= 0 || settings.angle_ >= 180 ||
        !AppendWorld(world, part) || stop.stop_requested()) {
        return result;
    }
    auto triangles = [&] {
        auto soup = SoupFrom(world);
        return TS::Tris::MakeFromSoup(&soup);
    }();
    world = {};
    if (!triangles || stop.stop_requested()) {
        return result;
    }
    TS::QuadOptions options;
    if (settings.limit_) {
        options.max_faces_ = settings.limit_;
    }
    options.preserve_sharp_ = settings.sharp_;
    options.sharp_angle_    = settings.angle_;

    /*
     * Conversion has no interruption callback. A cancelled job must never publish,
     * even if it passes every acceptance test.
     */
    TS::TrisQuad solver(std::move(triangles));
    const bool   accepted = solver.Convert(options);
    const auto&  report   = solver.Report();
    result.status_        = report.status_;
    if (!accepted || stop.stop_requested()) {
        return result;
    }
    const auto mesh = solver.GetSoup();
    if (!mesh || !report.watertight_ || !mesh->FacesCount() ||
        mesh->FacesCount() > UINT32_MAX / 4) {
        result.status_ = TS::QuadStatus::TOPOLOGY;
        return result;
    }

    /*
     * Preserve ordered groups of four vertices. Only the separate display geometry
     * gets triangulated, so loop selection and subdivision see the authored quads.
     */
    auto       cage    = std::make_shared<Cage>();
    const auto inverse = glm::inverse(glm::mat3(part.world_));
    cage->points_.reserve(mesh->VerticesCount());
    for (const auto& vertex : mesh->Vertices().View()) {
        const auto point = inverse * vertex;
        if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) {
            return {};
        }
        cage->points_.push_back(point);
    }
    /*
     * The quad solver emits packed corner rings and may omit the optional face-start array.
     */
    const auto counts  = mesh->FacesVerticesCount().View();
    const auto indices = mesh->FacesIndices().View();
    if (counts.size() != mesh->FacesCount() || indices.size() != counts.size() * 4) {
        result.status_ = TS::QuadStatus::TOPOLOGY;
        return result;
    }
    cage->offsets_.reserve(1 + counts.size());
    for (std::size_t i = 0; i < counts.size(); ++i) {
        if (counts[i] != 4 || stop.stop_requested()) {
            return {};
        }
        cage->offsets_.push_back(static_cast<std::uint32_t>((i + 1) * 4));
    }
    cage->corners_.assign(indices.begin(), indices.end());
    if (source.cage_->channels_) {
        // Channel snapshots can predate position-only edits. Project from current coordinates.
        const auto original = SculptSurface(*source.cage_);
        auto       target   = SculptSurface(*cage);
        if (!original || !target || !TS::Sculpter::Session::TransferChannels(*original, *target)) {
            return {.error_ = Reconstruction::Error::CHANNELS};
        }
        result.candidate_ = SculptDisplay(target);
    } else {
        result.candidate_ = EvaluateMesh(cage, {}, stop);
    }
    result.deviation_ = std::max(report.source_error_, report.result_error_);
    result.water_     = report.watertight_;
    result.error_     = result.candidate_ ? Reconstruction::Error::NONE
                                          : Reconstruction::Error::EXTRACTION;
    return result;
}

}

/**
 * @brief Resolve a local source and build both sides of an object-mode comparison.
 * @param part Document geometry, retained unchanged until a separate apply event.
 * @param settings Per-job options.
 * @param stop Worker cancellation token.
 * @return Result and comparison buffers sharing the same object coordinate system.
 */
Reconstruction RemeshObject(
    const ProjectPart& part, const RemeshSettings& settings, std::stop_token stop) {
    if (!part.cage_ || part.reference_ || part.locked_ || part.generator_ || stop.stop_requested()) {
        return {};
    }
    auto source = part;
    if (const auto& version = part.version_) {
        if (version->levels_ || version->rig_ || version->surface_ || version->text_ ||
            version->level_ > 0) {
            return {.error_ = Reconstruction::Error::CHANNELS};
        }
        if (version->tiles_) {
            source.cage_ = ResolveCage(*version);
        }
        source.version_.reset();
    }
    if (!source.cage_ || source.cage_->corners_.empty() || stop.stop_requested()) {
        return {};
    }
    const auto& offsets = source.cage_->offsets_;
    if (offsets.size() < 2 || offsets.front() || offsets.back() != source.cage_->corners_.size() ||
        !std::is_sorted(offsets.begin(), offsets.end())) {
        return {.status_ = TS::QuadStatus::INVALID_INPUT};
    }
    auto result = settings.voxel_
                      ? Reconstruct(source, settings.spacing_, true, stop, settings.fill_)
                      : Quadrangulate(source, settings, stop);
    if (stop.stop_requested()) {
        return {};
    }
    if (!result.candidate_) {
        return result;
    }
    const auto& after = *result.candidate_->cage_;
    if (settings.voxel_) {
        result.water_ = result.candidate_->sculpt_
                            ? result.candidate_->sculpt_->IsManifoldSurface(true)
                            : SoupFrom(after).IsManifoldSurface(true);
    }
    const auto original = part.version_ && part.version_->display_ && !part.version_->tiles_
                              ? part.version_
                              : EvaluateMesh(source.cage_, {}, stop);
    if (!original || stop.stop_requested()) {
        return {};
    }
    auto preview       = std::make_shared<RemeshPreview>();
    preview->original_  = offsets.size() - 1;
    preview->result_    = after.offsets_.size() - 1;
    preview->source_    = original->display_;
    preview->candidate_ = result.candidate_->display_;
    preview->before_    = Edges(*source.cage_, !settings.voxel_, stop);
    if (stop.stop_requested()) {
        return {};
    }
    preview->after_    = Edges(after, result.water_, stop);
    result.comparison_ = std::move(preview);
    return stop.stop_requested() ? Reconstruction{} : result;
}

}
