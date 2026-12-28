/**
 * @file carry-chamfer.cc
 * @brief Resolves held bevels before trying a concave support extension.
 * @details Adapted from SolidCraft chamfer_carrying_face and chamfer_sides_carrying_face. See
 * solid/NOTICE.
 */

#include "carried-face.h"
#include "carry-rim.h"
#include "held-kernel.h"

#include "solid/runtime/work-scope.h"

#include <cmath>
#include <numbers>

namespace XOS::TS::Solid {
namespace {

/**
 * @brief Checks a user-supplied length in the open SolidCraft distance interval.
 * @param value Side length in model units.
 * @return Whether this is a finite, supported distance.
 */
[[nodiscard]] bool ValidDistance(double value) noexcept {
    return value > 1.e-6 && value < 1.e6;
}

/**
 * @brief Keeps the ordinary result whenever possible and checks each candidate before publication.
 * @param body Immutable source stock.
 * @param picks Model-space edge queries.
 * @param law Equal or two-sided section law.
 * @return A checked closed result, absent if all eligible constructions fail.
 */
[[nodiscard]] std::optional<HeldBody>
Carry(const HeldBody& body, std::span<const glm::dvec3> picks, EdgeBlend law) {
    if (picks.empty() || picks.size() > 1000 || !ValidDistance(law.size_) ||
        WorkScope::Cancelled()) {
        return {};
    }
    const auto&                        source = body.Native();
    std::optional<Detail::CarriedFace> edge;
    if (picks.size() == 1 && law.kind_ != BlendKind::CHAMFER) {
        edge = Detail::CarriedFace::Read(source, picks.front(), law);
    }
    const bool flip = edge ? edge->edit_.flip_ : law.flip_;
    auto       ordinary =
        law.kind_ == BlendKind::CHAMFER
                  ? HeldKernel::Chamfer(body, picks, law.size_)
                  : HeldKernel::ChamferSides(body, picks, law.size_, law.kind_, law.second_, flip);
    if (WorkScope::Cancelled()) {
        return {};
    }
    if (ordinary) {
        return ordinary;
    }

    if (picks.size() == 1 && law.kind_ == BlendKind::CHAMFER) {
        edge = Detail::CarriedFace::Read(source, picks.front(), law);
    }
    const auto accept = [&](Body candidate) -> std::optional<HeldBody> {
        if (!candidate || !(candidate.Volume() > source.Volume()) || WorkScope::Cancelled()) {
            return {};
        }
        return HeldKernel::Hold(std::move(candidate));
    };
    if (edge) {
        if (auto prism = accept(edge->Section(source))) {
            return prism;
        }
        for (unsigned side = 0; side < 2; ++side) {
            if (auto carried = accept(edge->Extend(source, side))) {
                return carried;
            }
        }
    }
    return accept(Detail::FillPastRim(source, picks, law));
}

}

std::optional<HeldBody> HeldKernel::ChamferCarryingFace(
    const HeldBody&             body,
    std::span<const glm::dvec3> picks,
    double                      distance) {
    return Carry(body, picks, {0, BlendKind::CHAMFER, distance});
}

std::optional<HeldBody> HeldKernel::ChamferSidesCarryingFace(
    const HeldBody&             body,
    std::span<const glm::dvec3> picks,
    double                      distance,
    BlendKind                   kind,
    double                      second,
    bool                        flip) {
    if (kind == BlendKind::ANGLE) {
        if (!(second > 1.e-3 && second < std::numbers::pi - 1.e-3)) {
            return {};
        }
    } else if (kind != BlendKind::DISTANCES || !ValidDistance(second)) {
        return {};
    }
    return Carry(body, picks, {0, kind, distance, second, flip});
}

}
