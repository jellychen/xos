/**
 * @file repair-3pr-repair.cc
 * @brief Repair 3pr repair for triangle mesh.
 */

#include "repair-3pr.h"

#include "surface/mesh.h"
#include "convert/surface-mesh.h"
#include "convert/soup.h"
#include "surface/doctor/doctor.h"
#include "tris.h"

namespace XOS::TS {

/**
 * @brief Attempts to repair.
 * @return True on success, false if the input or operation is invalid.
 */
bool TrisRepair3dPrinter::TryRepair() {
    soup_ = {};
    if (!tris_ || tris_->Empty()) {
        return false;
    }

    auto soup = tris_->FixManifoldAndToSoup();
    if (!soup) {
        return false;
    }

    auto mesh = Convert::SoupConversion::ToMesh(soup.get());
    if (!mesh || mesh->FacesCount() != soup->FacesCount() || !Surface::Doctor::Repair(*mesh)) {
        return false;
    }

    /*
     * A polygon and its exported triangulation can differ on warped caps.
     * Audit the actual printing triangles after conversion and float rounding.
     */
    auto polygons  = Convert::SurfaceMesh::ToSoup(mesh.get());
    auto triangles = polygons ? Tris::MakeFromSoup(polygons.get()) : nullptr;
    if (!triangles || !triangles->IsManifold(true)) {
        return false;
    }
    auto output = triangles->ToSoup();
    if (!output || !output->Check() || output->FacesCount() * 3 != triangles->IndicesCount()) {
        return false;
    }
    auto finalMesh = Convert::SoupConversion::ToMesh(output.get());
    if (!finalMesh || finalMesh->FacesCount() != output->FacesCount() ||
        !Surface::Doctor::Inspect(*finalMesh).IsClean()) {
        return false;
    }
    soup_ = std::move(output);
    return true;
}

}
