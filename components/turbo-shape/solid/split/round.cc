/**
 * @file round.cc
 * @brief Preserves rational rims and concentric bores at axial cuts.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "round.h"
#include "division.h"
#include "plane-cut.h"
#include <array>
#include "solid/topo/periodic-turn.h"
#include "solid/topo/round-profile.h"

#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Interpolates the radius law of a full rational cylinder or frustum.
 * @param body Original closed shell.
 * @param tool Infinite plane perpendicular to the axis.
 * @param missed True only for a valid axial plane outside or on the end caps.
 * @return Independent lower and upper solids ordered by the tool normal, or no cut.
 */
std::optional<BodyParts> SplitRound(const Body& body, const PlaneForm& tool, bool& missed) {
    missed             = false;
    const auto profile = ReadCompleteRoundProfile(body);
    const auto frame   = CutFrame(tool);
    if (!frame || !profile) {
        return std::nullopt;
    }
    const auto [outer, inner] = *profile;
    const bool hollow         = inner != nullptr;

    /*
     * A near-axial plane is accepted only at arithmetic roundoff.
     */
    const auto   normal = glm::cross(frame->du_, frame->dv_);
    const double tilt   = glm::length(glm::cross(normal, outer->z_));
    if (!(tilt <= 32. * std::numeric_limits<double>::epsilon())) {
        return std::nullopt;
    }
    const double height =
        glm::dot(frame->origin_ - outer->origin_, normal) / glm::dot(normal, outer->z_);
    if (!(height > 0. && height < outer->height_)) {
        missed = std::isfinite(height);
        return std::nullopt;
    }
    const double radius = std::lerp(outer->radius_, outer->end_radius_, height / outer->height_);
    const double rest   = outer->height_ - height;
    PlaneForm    base{outer->origin_, outer->x_, glm::cross(outer->z_, outer->x_)};
    const auto   cut = [&](double start, double end, double length) {
        if (body.Shell().geometry_->turn_) {
            const double bore = hollow ? inner->radius_ : 0.;
            return PeriodicTurn::Create(
                std::array{
                    glm::dvec2(bore, 0.),
                    glm::dvec2(start, 0.),
                    glm::dvec2(end, length),
                    glm::dvec2(bore, length)},
                base);
        }
        return hollow ? Tube(start, inner->radius_, length, base)
                        : Frustum(start, end, length, base);
    };
    auto lower = cut(outer->radius_, radius, height);
    base.origin_ += height * outer->z_;
    auto upper = cut(radius, outer->end_radius_, rest);
    if (!lower || !upper) {
        return std::nullopt;
    }
    if (glm::dot(normal, outer->z_) < 0.) {
        std::swap(lower, upper);
    }
    return BodyParts{{lower}, {upper}};
}

/**
 * @brief Transfers wall trim ancestry by chart and side, leaving new circular rims untagged.
 * @param record Private operation record.
 * @param parts Result of a valid axial cut.
 * @param tool Original plane.
 * @return True if both pieces have the original chart topology.
 */
bool TraceRound(BodyDivision& record, const BodyParts& parts, const PlaneForm& tool) {
    const auto profile = ReadCompleteRoundProfile(record.source_);
    const auto frame   = CutFrame(tool);
    if (!profile || !frame || parts.back_.size() != 1 || parts.front_.size() != 1) {
        return false;
    }
    const auto& source  = record.source_.Shell();
    const bool  forward = glm::dot(glm::cross(frame->du_, frame->dv_), profile->outer_->z_) > 0.;
    record.pieces_.reserve(2);
    for (const bool front : {false, true}) {
        const auto& body  = front ? parts.front_.front() : parts.back_.front();
        const auto& shell = body.Shell();
        if (shell.faces_.size() != source.faces_.size() || !ReadCompleteRoundProfile(body)) {
            return false;
        }
        auto& piece        = record.pieces_.emplace_back();
        piece.body_        = body;
        piece.side_        = front ? PieceSide::FRONT : PieceSide::BACK;
        const unsigned cap = front == forward ? 0 : 1;
        piece.faces_.resize(shell.faces_.size());
        const bool     periodic = bool(source.geometry_->turn_);
        const unsigned retained = (1 - cap) * (periodic ? 2 : 1);
        piece.faces_[retained]  = retained;
        piece.edges_.resize(shell.edges_.size());
        for (std::size_t i = periodic ? 1 : 2; i < shell.faces_.size(); i += periodic ? 2 : 1) {
            piece.faces_[i] = i;
            std::array<std::optional<std::size_t>, 4> parents{};
            for (const auto& use : record.source_.FaceEdges(i)) {
                const auto side = source.geometry_->sides_[&use - source.uses_.data()];
                if (side >= parents.size() || parents[side]) {
                    return false;
                }
                parents[side] = use.edge_;
            }
            for (const auto& use : body.FaceEdges(i)) {
                const auto side = shell.geometry_->sides_[&use - shell.uses_.data()];
                if (side >= parents.size() || !parents[side]) {
                    return false;
                }
                if (side != cap) {
                    auto& id = piece.edges_[use.edge_];
                    if (id && id != parents[side]) {
                        return false;
                    }
                    id = parents[side];
                }
            }
        }
    }
    return true;
}

}
