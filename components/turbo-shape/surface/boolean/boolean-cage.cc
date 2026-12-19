/**
 * @file boolean-cage.cc
 * @brief Prepares concave Boolean caps for subdivision without changing the polygon preview.
 */

#include "boolean-cage.h"

#include "boolean-generator.h"

#include "boolean-result.h"
#include "surface/algorithms/face-partition.h"
#include "surface/algorithms/normals.h"
#include "surface/doctor/doctor.h"
#include "surface/scoped-recycler.h"

#include <utility>

namespace XOS::TS::Surface {

namespace {

/**
 * @brief Extends Boolean provenance as new diagonals split the original faces.
 * @param mesh Candidate owning all face slots.
 * @param mapping Original source for each surviving polygon.
 * @return Callback valid for this candidate and map.
 */
Detail::InheritFace InheritOrigin(const Mesh& mesh, BooleanMap& mapping) {
    return [&](Face parent, Face child) {
        const auto origin = mapping.faces_[parent.Index()];
        mapping.faces_.resize(mesh.FacesSize());
        mapping.faces_[child.Index()] = origin;
    };
}

}

/**
 * @brief Resolves diagnosed slivers while maintaining Boolean face provenance.
 * @param mesh Unpublished Boolean output.
 * @param mapping Local origins of the clipped polygons.
 * @param audit Inspection of this candidate.
 * @return True only after a clean inspection.
 */
bool Detail::StabilizeClipping(Mesh& mesh, BooleanMap& mapping, Doctor::Report audit) {
    return StabilizeClipping(mesh, std::move(audit), 0, InheritOrigin(mesh, mapping));
}

/**
 * @brief Prepares a crease cage without modifying cached Boolean topology.
 * @param base Checked control mesh or a new version to validate.
 * @param mapping Optional provenance on the final cage.
 * @return Private certified branch, or null on any failed partition.
 */
std::shared_ptr<Mesh> BooleanGenerator::PreviewCage(const Mesh& base, BooleanMap* mapping) {
    const auto* result = Evaluate(base);
    if (!result) {
        return {};
    }
    if (!cage_) {
        /*
         * Evaluate checks every input version before this point. Keep just
         * the last checked cage and its complete map, even on a geometry-only
         * request, so later selection queries need no new triangulation.
         */
        auto prepared  = std::make_shared<Detail::BooleanResult>();
        auto mesh      = result->mesh_->MakeSnapshot();
        prepared->map_ = result->map_;
        const Detail::ScopedRecycler scope;
        if (!Detail::PartitionCage(*mesh, InheritOrigin(*mesh, prepared->map_))) {
            return {};
        }
        if (mesh->FacesCount() != result->mesh_->FacesCount() &&
            (!Doctor::Inspect(*mesh).IsClean() || !RefreshNormalCaches(*mesh))) {
            return {};
        }
        prepared->mesh_ = std::move(mesh);
        cage_           = std::move(prepared);
    }
    auto preview = cage_->mesh_->MakeSnapshot();
    if (mapping) {
        *mapping = BooleanMap(cage_->map_);
    }
    return preview;
}

}
