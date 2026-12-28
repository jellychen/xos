/**
 * @file removing-fillet.cc
 * @brief Publishes a checked overflow-first round and its original removed picks together.
 * @details Adapted from SolidCraft HeldKernel::fillet_removing. See solid/NOTICE.
 */

#include "held-kernel.h"

#include "solid/runtime/work-scope.h"

namespace XOS::TS::Solid {

std::optional<RemovingResult<HeldBody>> HeldKernel::FilletRemoving(
    const HeldBody&             body,
    std::span<const glm::dvec3> picks,
    double                      radius,
    FilletTurn                  turn) {
    auto candidate = Solid::FilletRemoving(body.Native(), picks, radius, turn);
    if (!candidate || WorkScope::Cancelled()) {
        return {};
    }
    auto held = Hold(std::move(candidate->body_));
    if (!held || WorkScope::Cancelled()) {
        return {};
    }
    return RemovingResult<HeldBody>{std::move(*held), std::move(candidate->dropped_)};
}

}
