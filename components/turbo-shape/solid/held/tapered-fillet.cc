/**
 * @file tapered-fillet.cc
 * @brief Routes round selections through constant and room-limited profiles.
 * @details Adapted from SolidCraft fillet_tapered and blend_variable. See solid/NOTICE.
 */
#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "held-kernel.h"
#include "solid/runtime/work-scope.h"
#include "solid/topo/edge-pick.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
/**
 * @brief Distinguishes a blocked end from a free edge where a round may run over.
 * @details A failed constant solve alone does not establish insufficient room. Require a
 * transverse boundary shorter than the requested band and an inward turn at the far end.
 * @param shell Planar incidence with outward supports.
 * @param pair The two uses of the picked edge.
 * @param radius Desired contact radius.
 * @return True for a proved end obstruction on a convex crest.
 */
bool Blocked(const Boundary& shell, glm::uvec2 pair, double radius) {
    const auto normal = [&](unsigned h) {
        const auto& plane = shell.faces_[shell.loops_[shell.uses_[h].loop_].face_].plane_;
        return glm::normalize(glm::cross(plane.du_, plane.dv_));
    };
    const auto position = [&](unsigned h) { return shell.vertices_[shell.uses_[h].vertex_]; };
    const auto d        = glm::normalize(position(pair.y) - position(pair.x));
    const auto a = normal(pair.x), b = normal(pair.y);
    if (!(glm::dot(glm::cross(a, b), d) > 1.e-3)) {
        return false;
    }
    const auto reach = radius / std::tan(.5 * std::acos(std::clamp(-glm::dot(a, b), -1., 1.)));
    for (const auto h : {pair.x, pair.y}) {
        const auto& ring = shell.loops_[shell.uses_[h].loop_];
        const auto  prev = [&](unsigned k) {
            return k == ring.first_ ? ring.first_ + ring.size_ - 1 : k - 1;
        };
        for (const bool end : {false, true}) {
            const auto side  = end ? shell.uses_[h].next_ : prev(h);
            const auto along = position(shell.uses_[side].next_) - position(side);
            if (!(glm::length(along) <= reach)) {
                continue;
            }
            const auto wall   = end ? shell.uses_[side].next_ : prev(side);
            const auto toward = position(shell.uses_[wall].next_) - position(wall);
            const auto into   = glm::normalize(glm::cross(normal(h), toward));
            if (glm::dot(normal(shell.uses_[wall].twin_), into) > 1.e-9) {
                return true;
            }
        }
    }
    return false;
}
}

/**
 * @brief Keeps all edits private until both the solid and its ordered profiles are ready.
 * @param body Original stock.
 * @param picks Ordered selections on the stock.
 * @param radius Nominal rolling radius.
 * @return Retained result or no value, leaving the stock unchanged.
 */
std::optional<TaperedFillet>
HeldKernel::FilletTapered(const HeldBody& body, std::span<const glm::dvec3> picks, double radius) {
    if (picks.empty() || !(radius > 1.e-6 && radius < 1.e6) || WorkScope::Cancelled()) {
        return {};
    }
    if (auto constant = Fillet(body, picks, radius)) {
        if (WorkScope::Cancelled()) {
            return {};
        }
        return TaperedFillet{
            std::move(*constant), std::vector<std::optional<FilletTaper>>(picks.size())};
    }
    const auto& source = body.Native();
    const auto& shell  = source.Shell();
    if (picks.size() != 1 || shell.geometry_ || shell.seams_ || WorkScope::Cancelled()) {
        return {};
    }
    const auto hit = NearestEdge(source, picks.front());
    if (!hit || !Blocked(shell, shell.edges_[hit->edge_], radius)) {
        return {};
    }
    auto taper = FilletTaper::Fit(source, picks.front(), radius);
    if (!taper) {
        return {};
    }
    auto result = FilletVariable(body, picks.front(), taper->start_, taper->spline_);
    if (!result || WorkScope::Cancelled()) {
        return {};
    }
    TaperedFillet output{std::move(*result), {}};
    output.tapers_.push_back(std::move(taper));
    return output;
}
}
