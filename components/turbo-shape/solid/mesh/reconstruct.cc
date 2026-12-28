/**
 * @file reconstruct.cc
 * @brief Builds editable components only after checking closed fans, geometry and shell
 * containment.
 * @details C++20 adaptation of SolidCore meshfit and faceted exchange. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "shells.h"
#include "supports.h"

#include <cmath>
#include <limits>

namespace XOS::TS::Solid {

namespace Detail::Fit {
namespace {
/**
 * @brief Confirms planar reconstruction did not contact a neighboring shell or change depth.
 * @param result Finished shells.
 * @param budget Shared cancellation and winding allowance.
 * @return True for unchanged material and cavity relationships.
 */
bool CheckParts(const MeshReconstruction& result, Budget& budget) {
    MeshRepair         combined;
    std::vector<Index> owners;
    for (Index i = 0; i < result.shells_.size(); ++i) {
        const auto& body = result.shells_[i];
        const auto  tris = body.Triangles();
        const auto& p    = body.Shell().vertices_;
        if (tris.empty() || combined.triangles_.size() + tris.size() > 1000000) {
            return false;
        }
        const auto base = Index(combined.positions_.size());
        combined.positions_.insert(combined.positions_.end(), p.begin(), p.end());
        for (auto t : tris) {
            combined.triangles_.push_back(t + base);
            owners.push_back(i);
        }
    }
    auto verified = Separate(combined, std::move(owners), budget);
    return verified && verified->depth_ == result.depth_;
}
}
}

/**
 * @brief Accumulates the material volume with odd-depth shells subtracted.
 * @return Volume in cubic mm or NaN for inconsistent shell metadata.
 */
double MeshReconstruction::Volume() const noexcept {
    if (depth_.size() != shells_.size()) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    double volume = 0.;
    for (std::size_t i = 0; i < shells_.size(); ++i) {
        volume += (depth_[i] % 2 ? -1. : 1.) * shells_[i].Volume();
    }
    return volume;
}

/**
 * @brief Converts source facets into a complete inspected shell set in source order.
 * @param positions Input vertices in mm.
 * @param triangles Indexed facets.
 * @param tolerance Maximum accepted shape deviation in mm.
 * @return All certified shells or no body on any failure.
 */
std::optional<MeshReconstruction> ReconstructMesh(
    std::span<const glm::dvec3> positions,
    std::span<const glm::uvec3> triangles,
    double                      tolerance) {
    return ReconstructMesh(positions, triangles, tolerance, RoundWalls::PERIODIC);
}

/**
 * @brief Certifies source containment before reconstructing every shell.
 * @param positions Model coordinates in mm.
 * @param triangles Indexed source facets.
 * @param tolerance Allowed fitting deviation in mm.
 * @param walls Layout for complete round walls.
 * @return Verified set of shells with the original nesting or no result.
 */
std::optional<MeshReconstruction> ReconstructMesh(
    std::span<const glm::dvec3> positions,
    std::span<const glm::uvec3> triangles,
    double                      tolerance,
    RoundWalls                  walls) {
    if (walls != RoundWalls::PERIODIC && walls != RoundWalls::SPLIT) {
        return std::nullopt;
    }
    namespace Fit = Detail::Fit;
    const std::function<bool()> stop;
    Fit::Budget                 budget{stop};
    MeshRepair                  mesh;
    if (!(tolerance >= 1.e-6 && tolerance <= 1.) || !budget.Allow() ||
        !Fit::Weld(mesh, positions, triangles, tolerance) || !Fit::Prepare(mesh, tolerance)) {
        return std::nullopt;
    }
    for (auto t : mesh.triangles_) {
        if (!(glm::length(Fit::Cross(mesh, t)) > 1.e-9)) {
            return std::nullopt;
        }
    }
    auto groups = Fit::Orient(mesh, true);
    auto shells = Fit::Separate(mesh, std::move(groups), budget);
    if (!shells) {
        return std::nullopt;
    }

    MeshReconstruction result;
    result.depth_ = std::move(shells->depth_);
    result.shells_.reserve(result.depth_.size());
    const bool single   = result.depth_.size() == 1;
    const bool analytic = mesh.triangles_.size() <= 50000;
    if (analytic) {
        for (const auto& part : shells->parts_) {
            if (!budget.Allow()) {
                return std::nullopt;
            }
            auto body = Fit::Analytic(part, tolerance, single, walls);
            if (!body || !body.Check()) {
                break;
            }
            result.shells_.push_back(std::move(body));
        }
        if (result.shells_.size() == result.depth_.size() &&
            (single || Fit::CheckParts(result, budget)) && budget.Allow()) {
            result.kind_ = ReconstructionKind::ANALYTIC;
            return result;
        }
        result.shells_.clear();
    }
    for (const auto& part : shells->parts_) {
        if (!budget.Allow()) {
            return std::nullopt;
        }
        auto body = Fit::Faceted(part);
        if (!body || !body.Check()) {
            return std::nullopt;
        }
        result.shells_.push_back(std::move(body));
    }
    if (!single && !Fit::CheckParts(result, budget)) {
        return std::nullopt;
    }
    if (!(result.Volume() > 0.) || !budget.Allow()) {
        return std::nullopt;
    }
    return result;
}

}
