/**
 * @file repair-projection.cc
 * @brief Repairs a triangle surface using an exterior shell and constrained projection.
 */

#include "repairman.h"
#include "exterior-shell.h"
#include "soup/soup-creator.h"

namespace XOS::TS {

/**
 * @brief Extracts the exterior shell and projects it onto the input triangles.
 * @return Repaired triangle soup, or null for empty input or a failed reconstruction.
 * @throws std::runtime_error If a face is not triangular.
 */
std::shared_ptr<Soup> SoupRepairman::Remesh1() {
    if (!soup_ || soup_->Empty()) {
        return {};
    }

    const auto vc = soup_->VerticesCount();
    const auto fc = soup_->FacesCount();
    if (vc <= 0 || fc <= 0) {
        return {};
    }

    const auto& positions = soup_->Vertices();
    const auto& corners   = soup_->FacesIndices();
    const auto& counts    = soup_->FacesVerticesCount();
    for (size_t f = 0; f < fc; ++f) {
        if (counts[f] != 3) {
            throw std::runtime_error("face indices count must be 3");
        }
    }
    if (corners.Count() != fc * 3) {
        return {};
    }

    Detail::TriangleProjector source({positions.Data(), vc}, {corners.Data(), corners.Count()});
    auto                      shell = Detail::ExteriorShell(source);
    if (!shell.Count()) {
        return {};
    }
    Detail::ProjectShell(source, shell);
    SoupCreator builder;
    builder.ReserveVerticesCount(shell.points_.size());
    builder.ReserveFacesCount(shell.Count());
    for (const auto& point : shell.points_) {
        builder.AddVertex(glm::vec3(point));
    }

    for (size_t f = 0; f < shell.Count(); ++f) {
        const auto face = shell.Loop(f);
        builder.AddTriangle(face[0], face[1], face[2]);
    }

    return builder.Build();
}

/**
 * @brief Reconstructs an exterior shell around the input triangles.
 * @param soup Shared soup handle.
 * @return Repaired triangle soup, or null for empty input or a failed reconstruction.
 * @throws std::runtime_error If a face is not triangular.
 */
std::shared_ptr<Soup> SoupRepairman::TryRemesh1(std::shared_ptr<Soup> soup) {
    SoupRepairman repairmane(std::move(soup));
    return repairmane.Remesh1();
}

}
