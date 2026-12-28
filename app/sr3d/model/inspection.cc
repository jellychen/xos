/**
 * @file inspection.cc
 * @brief Inspect the same indexed world geometry written by the mesh codecs.
 */
#include "inspection.h"
#include "inspection-sites.h"
#include "collapsed-triangle.h"
#include "repair-diff.h"
#include "bed-placement.h"
#include "sculpt-tiles.h"
#include "world-geometry.h"
#include "file-write.h"
#include "topology.h"
#include "components/nerion/scene/geometry.h"
#include "soup/io/io.h"
#include "soup/soup.h"
#include "soup/doctor/doctor.h"
#include <algorithm>
#include <glm/matrix.hpp>
#include <cmath>
#include <utility>

namespace XOS::Sr3d::Detail {
/** @brief Keep polygon rings for raw meshes and use the evaluated tessellation for live levels. */
bool AppendWorld(Cage& out, const ProjectPart& part) {
    if (part.version_ && part.version_->tiles_) {
        auto current  = part;
        current.cage_ = ResolveCage(*part.version_);
        current.version_.reset();
        return AppendWorld(out, current);
    }
    const auto determinant = glm::determinant(part.world_);
    if (!part.cage_ || !std::isfinite(determinant) || determinant == 0) {
        return false;
    }
    const auto base   = out.points_.size();
    const auto append = [&](glm::vec3 p) {
        glm::vec3 q = part.world_ * glm::vec4(p, 1);
        if (!std::isfinite(q.x) || !std::isfinite(q.y) || !std::isfinite(q.z)) {
            return false;
        }
        out.points_.push_back(q);
        return true;
    };
    const auto face = [&](std::span<const uint32_t> ids) {
        if (ids.size() < 3 || ids.size() + out.corners_.size() > UINT32_MAX) {
            return false;
        }
        for (auto id : ids) {
            if (id + base >= out.points_.size() || id + base > UINT32_MAX) {
                return false;
            }
            out.corners_.push_back(id + base);
        }
        if (determinant < 0) {
            std::reverse(out.corners_.begin() + out.offsets_.back(), out.corners_.end());
        }
        out.offsets_.push_back(out.corners_.size());
        return true;
    };
    if (part.version_ && part.version_->level_ > 0) {
        const auto& mesh = *part.version_->display_;
        if (!base) {
            out.points_.reserve(mesh.Vertices().size());
            out.corners_.reserve(mesh.Indices().size());
            out.offsets_.reserve(1 + mesh.Indices().size() / 3);
        }
        for (const auto& v : mesh.Vertices()) {
            auto p = v.position_;
            if (!append({p.x_, p.y_, p.z_})) {
                return false;
            }
        }
        const std::span<const uint32_t> ids = mesh.Indices();
        if (ids.size() % 3) {
            return false;
        }
        for (size_t i = 0; i < ids.size(); i += 3) {
            if (!face(ids.subspan(i, 3))) {
                return false;
            }
        }
    } else {
        if (!base) {
            out.points_.reserve(part.cage_->points_.size());
            out.corners_.reserve(part.cage_->corners_.size());
            out.offsets_.reserve(part.cage_->offsets_.size());
        }
        for (auto p : part.cage_->points_) {
            if (!append(p)) {
                return false;
            }
        }
        for (size_t i = 1; i < part.cage_->offsets_.size(); ++i) {
            if (!face(part.cage_->Face(i - 1))) {
                return false;
            }
        }
    }
    return out.points_.size() > base;
}

/** @brief Adapt compact indexed rings without welding unrelated objects. */
TS::Soup SoupFrom(const Cage& data) {
    const auto n = data.offsets_.size() - 1;
    TS::Soup   soup(data.points_.size(), 0, 0, 0, 0, data.corners_.size(), n, n, 0);
    std::copy(data.points_.begin(), data.points_.end(), soup.Vertices().View().begin());
    std::copy(data.corners_.begin(), data.corners_.end(), soup.FacesIndices().View().begin());
    for (size_t i = 0; i < n; ++i) {
        soup.FacesVerticesStart().View()[i] = data.offsets_[i];
        soup.FacesVerticesCount().View()[i] = data.Face(i).size();
    }
    return soup;
}

/**
 * @brief Apply optional placement to the evaluated export buffer on the file worker.
 * @param project Immutable snapshot captured when the dialog was opened.
 * @param selected Export only selected rows if set.
 * @param path Destination file.
 * @param position World or centered print bed coordinates.
 * @return Whether a complete mesh was committed.
 */
bool ExportMesh(
    const Project&               project,
    bool                         selected,
    const std::filesystem::path& path,
    ExportPosition               position) {
    return CommitFile(path, [&](const auto& tmp) {
        Cage data;
        for (const auto& part : project) {
            if (part.reference_ || part.hidden_ || (selected && !part.selected_)) {
                continue;
            }
            if (!AppendWorld(data, part)) {
                return false;
            }
        }
        if (data.corners_.empty() || data.points_.empty()) {
            return false;
        }
        if (position == ExportPosition::BED_CENTER) {
            // Measure after applying mirrors, subdivision and the scope filter. One shared
            // translation keeps assembled parts registered even when their heights differ.
            auto low  = data.points_.front();
            auto high = low;
            for (const auto& point : data.points_) {
                low  = glm::min(low, point);
                high = glm::max(high, point);
            }
            const auto origin = BedOrigin(low, high);
            for (auto& point : data.points_) {
                point -= origin;
                if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) {
                    return false;
                }
            }
        }
        const auto soup = SoupFrom(data);
        return TS::SoupIO::SaveFile(&soup, tmp);
    });
}

/**
 * @brief Inspect world geometry and publish only candidates passing an independent recheck.
 * @param part Immutable source in the current placement.
 * @param repair Request an editable candidate in addition to the report.
 * @param cap Allow filling open boundaries when repairing.
 * @param stop Cancellation token for this inspection.
 * @return Source findings, with committed output face IDs only for a verified candidate.
 */
Inspection InspectPart(const ProjectPart& part, bool repair, bool cap, std::stop_token stop) {
    if (part.version_ && part.version_->tiles_) {
        auto current  = part;
        current.cage_ = ResolveCage(*part.version_);
        current.version_.reset();
        auto resolved       = InspectPart(current, repair, cap, stop);
        resolved.collapsed_ = 0;
        return resolved;
    }
    Inspection                 result;
    std::shared_ptr<Cage>      cage;
    std::vector<std::uint32_t> changed, inferred;
    // Release the doctor's scratch buffers before independent verification and display upload.
    {
        Cage data;
        if (stop.stop_requested() || !AppendWorld(data, part) || data.corners_.empty()) {
            return {};
        }
        auto soup = SoupFrom(data);
        {
            auto r = TS::SoupDoctor::Inspect(soup);
            result = Inspection{
                r.valid_ && r.complete_,
                r.IsClean(),
                r.non_manifold_edges_.size() + r.non_manifold_vertices_.size() +
                    r.inconsistent_edges_.size() + r.degenerate_edges_.size() +
                    r.degenerate_faces_.size() + r.duplicate_faces_.size() +
                    r.reversed_faces_.size() + r.isolated_vertices_.size() +
                    r.coincident_vertices_.size() + r.zero_volume_shells_.size() +
                    r.invalid_vertices_.size() + r.unresolved_faces_.size(),
                r.open_edges_.size(),
                r.intersections_.size()};
            result.partial_ = r.valid_ && !r.complete_;
            /*
             * An incomplete search can also mean duplicates or an unsplittable polygon.
             * Offer recovery only if local coordinates explain every unresolved face.
             */
            const auto& missing = r.unresolved_faces_;
            if (result.partial_ && !missing.empty() && r.duplicate_faces_.empty() &&
                missing.size() < data.offsets_.size() - 1 && CanFilterTriangles(part) &&
                std::ranges::all_of(missing, [&](std::uint32_t id) {
                    return !stop.stop_requested() && id < data.offsets_.size() - 1 &&
                           HasCoincidentCorners(*part.cage_, id);
                })) {
                result.collapsed_ = missing.size();
            }
            if (!result.clean_ && r.valid_) {
                result.sites_ = LocateSites(data, r, result.openings_, stop);
            }
        }
        data = {};
        if (!repair || result.clean_ || !result.complete_ || stop.stop_requested() ||
            part.locked_ || part.cage_->channels_ ||
            (part.version_ && (part.version_->level_ || part.version_->levels_)) ||
            (!cap && result.open_)) {
            return result;
        }
        TS::SoupDoctor::Options options;
        if (!cap || !result.open_) {
            options.max_deviation_ = .1;
        }
        TS::SoupDoctor::Report remaining;
        if (!TS::SoupDoctor::Repair(soup, options, &remaining) || !remaining.IsClean() ||
            stop.stop_requested()) {
            return result;
        }
        cage = std::make_shared<Cage>();
        cage->points_.reserve(soup.Vertices().View().size());
        const auto inverse = glm::inverse(part.world_);
        for (auto p : soup.Vertices().View()) {
            cage->points_.push_back(inverse * glm::vec4(p, 1));
        }
        ReadPolygons(*cage, soup);
        if (cage->corners_.empty()) {
            return result;
        }
        if (glm::determinant(inverse) < 0) {
            for (size_t i = 1; i < cage->offsets_.size(); ++i) {
                std::reverse(
                    cage->corners_.begin() + cage->offsets_[i - 1],
                    cage->corners_.begin() + cage->offsets_[i]);
            }
        }
        changed  = std::move(remaining.changed_faces_);
        inferred = std::move(remaining.details_.inferred_faces_);
    }
    auto candidate = EvaluateMesh(cage, {}, stop);
    if (!candidate || stop.stop_requested()) {
        return result;
    }
    ProjectPart check = part;
    check.version_    = candidate;
    check.cage_       = cage;
    auto verified     = InspectPart(check, false, false, stop);
    if (verified.complete_ && verified.clean_ && !stop.stop_requested()) {
        result.difference_ = BuildRepairDiff(*part.cage_, *cage, changed, inferred, stop);
        if (stop.stop_requested()) {
            return {};
        }
        result.rechecked_ = std::make_shared<Inspection>(std::move(verified));
        result.changed_   = changed.size();
        result.candidate_ = std::move(candidate);

        /*
         * Reversing reflected polygons changes winding only. Doctor output IDs still
         * index the candidate cage directly, independently of the display tessellation.
         */
        if (!inferred.empty()) {
            result.inferred_faces_ =
                std::make_shared<const std::vector<std::uint32_t>>(std::move(inferred));
        }
    }
    return result;
}
}
