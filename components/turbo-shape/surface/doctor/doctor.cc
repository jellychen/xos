/**
 * @file doctor.cc
 * @brief Commits a repaired solid only after a complete audit of its final coordinates.
 */

#include "repair.h"

#include "surface/algorithms/normals.h"
#include "surface/scoped-recycler.h"

#include <stdexcept>

namespace XOS::TS::Surface::Doctor {

namespace {

/**
 * @brief Runs each topology-changing operation once and refreshes handles after any rebuild.
 * @param mesh Immutable input version.
 * @param before Original diagnostic selections with the current failure stage.
 * @param options Repair tolerances and limits.
 * @param after Final inspection on the candidate.
 * @return A verified independent solid or null when a defect could not be removed.
 */
std::shared_ptr<Mesh>
Prepare(const Mesh& mesh, Report& before, const Options& options, Report& after) {
    before.repair_error_ = RepairError::INVALID_INPUT;
    if (!mesh.FacesCount() || !before.invalid_vertices_.empty()) {
        return {};
    }
    before.repair_error_ = RepairError::TOPOLOGY;
    const Surface::Detail::ScopedRecycler scope;
    auto                                  candidate = Detail::Rebuild(mesh, before, options);
    if (!candidate) {
        return {};
    }
    const Report* current = &before;
    const auto    refresh = [&] {
        after   = Inspect(*candidate, options);
        current = &after;
    };
    if (!candidate->SharesStateWith(mesh)) {
        refresh();
    }

    /*
     * Open faces can hide both crossings and inverted components. Inspect the
     * newly filled surface before making any decisions about solid interiors.
     */
    if (!current->manifold_) {
        return {};
    }
    if (!current->open_halfedges_.empty()) {
        before.repair_error_ = RepairError::BOUNDARY;
        if (!Detail::Seal(*candidate, *current, options)) {
            return {};
        }
        refresh();
    }
    if (!current->watertight_ || !current->complete_) {
        before.repair_error_ = RepairError::INCOMPLETE;
        return {};
    }
    if (!current->intersections_.empty()) {
        before.repair_error_ = RepairError::INTERSECTION;
        if (!Detail::Resolve(*candidate, *current, options)) {
            return {};
        }
        refresh();
    }
    if (!current->reversed_faces_.empty()) {
        before.repair_error_ = RepairError::ORIENTATION;
        candidate            = Detail::Rebuild(*candidate, *current, options);
        if (!candidate) {
            return {};
        }
        refresh();
    }
    before.repair_error_ = RepairError::VALIDATION;
    if (!after.IsClean()) {
        return {};
    }
    if (candidate->GetVertexProperty<Normal>("v:normal")) {
        VertexNormals(*candidate);
    } else if (candidate->GetFaceProperty<Normal>("f:normal")) {
        FaceNormals(*candidate);
    }
    return candidate;
}

}

/**
 * @brief Performs all speculative edits on private copy-on-write versions.
 * @param mesh Caller-owned surface.
 * @param options Effective tolerance policy.
 * @param remaining Optional diagnostics for the version actually left in the caller.
 * @return True only for a completely verified solid.
 * @throws std::invalid_argument For invalid tolerance values.
 */
bool Repair(Mesh& mesh, const Options& options, Report* remaining) {
    auto report = Inspect(mesh, options);
    bool clean  = report.IsClean();
    if (!clean) {
        Report                after;
        std::shared_ptr<Mesh> candidate;
        try {
            candidate = Prepare(mesh, report, options, after);
        } catch (const std::logic_error&) {
            /*
             * A complex fan or rejected polygon can invalidate a reconstruction.
             * Do not expose any selections from the discarded candidate.
             */
            candidate.reset();
        }
        if (candidate) {
            mesh   = *candidate;
            report = std::move(after);
            clean  = true;
        }
    }
    if (remaining) {
        *remaining = std::move(report);
    }
    return clean;
}

}
