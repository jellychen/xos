/**
 * @file face-edit.cc
 * @brief Applies held support edits and publishes one-step face ancestry atomically.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#include "held-kernel.h"

#include "solid/offset/intersection.h"
#include "solid/offset/offset.h"
#include "solid/query/body-query.h"
#include "solid/topo/round-profile.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point  = glm::dvec3;
using Change = FaceEditHistory::Change;
using Index  = std::uint32_t;

/**
 * @brief Checks a signed clearance before resolving any picks.
 * @param value Distance in model units.
 * @return True inside the supported nonzero range.
 */
bool Clearance(double value) noexcept {
    return std::abs(value) > 1.e-9 && std::abs(value) <= 1.e6;
}

/**
 * @brief Publishes an edit whose planar supports or axial charts keep their source ids.
 * @param body Source handle.
 * @param candidate Independent result.
 * @param moved Source supports changed in this step.
 * @param history Optional face origins.
 * @return Checked solid or no value if the result fails inspection.
 */
std::optional<HeldBody> Edited(
    const HeldBody&              body,
    Body                         candidate,
    std::span<const std::size_t> moved,
    FaceEditHistory*             history) {
    if (!candidate) {
        return {};
    }
    const bool unchanged = &candidate.Shell() == &body.Native().Shell();
    auto       result    = unchanged ? std::optional(body) : HeldKernel::Hold(std::move(candidate));
    if (result && history) {
        FaceEditHistory step;
        const auto      count = body.Native().Shell().faces_.size();
        const auto      round = Detail::ReadRoundProfile(body.Native());
        if (result->Native().Shell().faces_.size() == count &&
            (!round || Detail::ReadRoundProfile(result->Native()))) {
            step.faces_.reserve(count);
            for (Index i = 0; i < count; ++i) {
                step.faces_.emplace_back(Change::KEPT, i);
            }
            if (!unchanged) {
                for (const auto f : moved) {
                    step.faces_[f].first = Change::MODIFIED;
                    if (round && f >= 2) {
                        step.faces_[f ^ 1].first = Change::MODIFIED;
                    }
                }
            }
        }
        *history = std::move(step);
    }
    return result;
}

/**
 * @brief Thickens a disk or annulus on a two-chart solid with its outward cap orientation.
 * @param body Source solid.
 * @param face Native cap id.
 * @param distance Signed thickness in cap coordinates.
 * @param symmetric Split the thickness between sides.
 * @return Axial solid or an invalid candidate.
 */
Body Cap(const Body& body, Index face, double distance, bool symmetric) {
    const auto profile = Detail::ReadCompleteRoundProfile(body);
    if (profile && body.Shell().geometry_->turn_) {
        if (face != 0 && face != 2) {
            return {};
        }
        face /= 2;
    }
    if (!profile || face > 1) {
        return {};
    }
    const auto&   a = *profile->outer_;
    CircularSheet disk;
    disk.plane_ = {
        face ? a.origin_ + a.height_ * a.z_ : a.origin_,
        a.x_,
        glm::cross(face ? a.z_ : -a.z_, a.x_)};
    disk.radius_       = face ? a.end_radius_ : a.radius_;
    disk.inner_radius_ = profile->inner_ ? profile->inner_->radius_ : 0.;
    return Solid::Thicken(disk, distance, symmetric);
}
}

/**
 * @brief Moves picked supports along their outward normals and retrims their neighbors.
 * @param body Checked source solid.
 * @param at Bounded face picks. Repeated picks move the support only once.
 * @param distance Signed normal shift.
 * @param history Optional face ancestry written only on success.
 * @return Checked solid or no value if a pick or reconstruction fails.
 */
std::optional<HeldBody> HeldKernel::OffsetFaces(
    const HeldBody&             body,
    std::span<const glm::dvec3> at,
    double                      distance,
    FaceEditHistory*            history) {
    if (!Clearance(distance)) {
        return {};
    }
    const auto chosen = BodyQuery(body.Native()).PickFaces(at);
    if (!chosen) {
        return {};
    }
    return Edited(body, Solid::OffsetFaces(body.Native(), *chosen, distance), *chosen, history);
}

/**
 * @brief Builds a clearance tool by offsetting selected or all supports.
 * @param body Checked tool.
 * @param faces Omit for the entire tool. An explicit selection must be nonempty.
 * @param distance Signed clearance.
 * @param round Optional blend radius. Unsupported blends fail atomically.
 * @param history Optional face ancestry written only on success.
 * @return Checked tool or no value for unsupported geometry.
 */
std::optional<HeldBody> HeldKernel::OffsetTool(
    const HeldBody&                            body,
    std::optional<std::span<const glm::dvec3>> faces,
    double                                     distance,
    std::optional<double>                      round,
    FaceEditHistory*                           history) {
    if (!Clearance(distance) || round) {
        return {};
    }
    if (faces) {
        return OffsetFaces(body, *faces, distance, history);
    }
    std::vector<std::size_t> all(body.Native().Shell().faces_.size());
    std::iota(all.begin(), all.end(), std::size_t(0));
    return Edited(body, Solid::OffsetFaces(body.Native(), all, distance), all, history);
}

/**
 * @brief Turns one support about an axis and translates it in world coordinates.
 * @param body Checked solid.
 * @param at Point on the bounded face.
 * @param translate Displacement after rotation.
 * @param origin Axis origin.
 * @param axis Nonzero rotation axis.
 * @param angle Signed rotation in radians.
 * @param history Optional face ancestry written only on success.
 * @return Checked solid or no value if trimming fails.
 */
std::optional<HeldBody> HeldKernel::TransformFace(
    const HeldBody&  body,
    glm::dvec3       at,
    glm::dvec3       translate,
    glm::dvec3       origin,
    glm::dvec3       axis,
    double           angle,
    FaceEditHistory* history) {
    const auto chosen = BodyQuery(body.Native()).PickFaces(std::span(&at, 1));
    if (!chosen) {
        return {};
    }
    auto candidate =
        Solid::TransformFace(body.Native(), chosen->front(), translate, origin, axis, angle);
    return Edited(body, std::move(candidate), *chosen, history);
}

/**
 * @brief Tilts picked walls inward along the pull direction about their neutral sections.
 * @param body Checked solid.
 * @param faces Points on the selected walls.
 * @param neutral Fixed plane.
 * @param pull Direction of withdrawal.
 * @param angle Signed draft in radians.
 * @param history Optional face ancestry written only on success.
 * @return Checked solid or no value on failure.
 */
std::optional<HeldBody> HeldKernel::Draft(
    const HeldBody&             body,
    std::span<const glm::dvec3> faces,
    const PlaneForm&            neutral,
    glm::dvec3                  pull,
    double                      angle,
    FaceEditHistory*            history) {
    const auto normal = glm::cross(neutral.du_, neutral.dv_);
    if (!(std::abs(glm::dot(glm::normalize(normal), glm::normalize(pull))) >= 1.e-9)) {
        return {};
    }
    const auto chosen = BodyQuery(body.Native()).PickFaces(faces);
    if (!chosen) {
        return {};
    }
    auto candidate = Solid::Draft(body.Native(), *chosen, neutral.origin_, normal, pull, angle);
    return Edited(body, std::move(candidate), *chosen, history);
}

/**
 * @brief Hollows a solid inward and trims the openings on their original supports.
 * @param body Checked source solid.
 * @param open Points on faces to open.
 * @param thickness Positive wall thickness.
 * @param history Optional face ancestry written only on success.
 * @return Checked hollow solid or no value on failure.
 */
std::optional<HeldBody> HeldKernel::Shell(
    const HeldBody&             body,
    std::span<const glm::dvec3> open,
    double                      thickness,
    FaceEditHistory*            history) {
    if (!(thickness >= 2. * ZoneTolerance() && thickness <= 1.e6)) {
        return {};
    }
    // The original vertex zones must remain separate from the new face zone.
    // The reference merge can report success after collapsing an entire wall.
    const double vertexZone = body.tolerances_ && !body.tolerances_->empty()
                                  ? *std::ranges::max_element(*body.tolerances_)
                                  : body.UniformTolerance();
    if (thickness <= vertexZone + ZoneTolerance()) {
        return {};
    }
    const auto chosen = BodyQuery(body.Native()).PickFaces(open);
    if (!chosen) {
        return {};
    }
    std::vector<Index> origins;
    auto               result =
        Hold(Detail::OffsetShell(body.Native(), *chosen, -thickness, history ? &origins : nullptr));
    if (result && history) {
        FaceEditHistory            step;
        std::vector<unsigned char> removed(body.Native().Shell().faces_.size());
        for (auto f : *chosen) {
            removed[f] = 1;
        }
        step.faces_.reserve(origins.size());
        for (std::size_t i = 0; i < origins.size(); ++i) {
            const auto f      = origins[i];
            const auto change = removed[f]
                                    ? Change::RIM
                                    : (i && origins[i - 1] == f ? Change::OFFSET : Change::KEPT);
            step.faces_.emplace_back(change, f);
        }
        *history = std::move(step);
    }
    return result;
}

/**
 * @brief Builds a solid from a connected open sheet.
 * @param sheet Checked sheet with compatible face orientations.
 * @param thickness Signed distance along the sheet normal.
 * @param symmetric Allocate half the magnitude on each side.
 * @param history Optional ancestry in local sheet ids written only on success.
 * @return Checked solid or no value for an invalid wall or unsupported sheet.
 */
std::optional<HeldBody> HeldKernel::Thicken(
    const HeldSheet& sheet,
    double           thickness,
    bool             symmetric,
    FaceEditHistory* history) {
    const auto   ids   = sheet.Incidence().Faces().Ids();
    const double width = std::abs(thickness);
    if (ids.empty() || sheet.Rims().empty() || !(width >= 2. * ZoneTolerance() && width <= 1.e6)) {
        return {};
    }
    const bool reversed = *sheet.Reversed(0);
    for (std::size_t f = 1; f < ids.size(); ++f) {
        if (sheet.Reversed(f) != reversed) {
            return {};
        }
    }
    const auto&  body     = sheet.Source().Native();
    const double distance = reversed ? -thickness : thickness;
    if (body.Shell().geometry_) {
        if (ids.size() != 1) {
            return {};
        }
        auto result = Hold(Cap(body, Index(ids.front()), distance, symmetric));
        if (result && history) {
            history->faces_.clear();
        }
        return result;
    }
    const double             low   = symmetric ? -.5 * width : std::min(0., distance);
    const double             high  = symmetric ? .5 * width : std::max(0., distance);
    const auto               edges = sheet.Incidence().Edges().Ids();
    const std::vector<Index> selected(ids.begin(), ids.end());
    std::vector<Index>       rim;
    FaceEditHistory          step;
    if (history) {
        const auto near  = symmetric ? Change::MODIFIED : Change::KEPT;
        const bool first = symmetric ? reversed : distance < 0.;
        step.faces_.reserve(2 * ids.size() + edges.size());
        for (Index i = 0; i < ids.size(); ++i) {
            step.faces_.emplace_back(first ? near : Change::OFFSET, i);
            step.faces_.emplace_back(first ? Change::OFFSET : near, i);
        }
    }
    for (const auto& loop : sheet.Rims()) {
        for (const auto& use : loop) {
            rim.push_back(Index(edges[use.first]));
            if (history) {
                step.faces_.emplace_back(Change::WALL, use.first);
            }
        }
    }
    auto result = Hold(Detail::ThickenPlanes(body, selected, rim, low, high));
    if (result && history) {
        *history = std::move(step);
    }
    return result;
}

}
