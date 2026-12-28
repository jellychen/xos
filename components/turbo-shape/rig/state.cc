/**
 * @file state.cc
 * @brief Validates rest data, weights and final evaluated meshes.
 */

#include "state.h"

#include "soup/doctor/doctor.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Rig::Detail {

namespace {

/**
 * @brief Checks the count and components of one optional attribute stream.
 * @param values Packed vertex, face or corner attribute.
 * @param count Required size for a nonempty stream.
 * @return True for missing or well-formed data.
 */
bool FiniteLayer(const auto& values, size_t count) {
    return values.Empty() ||
           (values.Count() == count && std::ranges::all_of(values.View(), [](const auto& value) {
                return !glm::any(glm::isnan(value)) && !glm::any(glm::isinf(value));
            }));
}

}

/**
 * @brief Checks an evaluated mesh whose bind topology has already passed the closed fan test.
 * @param mesh Private position-only duplicate with refreshed normals.
 * @return True when dynamic attributes and the entire solid remain valid.
 */
bool SafePreview(const Soup& mesh) {
    /*
     * Inspect checks finite positions, vertex fans, closed incidence, degeneracy,
     * orientation and intersections on the actual stored coordinates. It already
     * walks every fan. Color and UV arrays are unchanged by deformation.
     */
    return FiniteLayer(mesh.VerticesNormal(), mesh.Vertices().Count()) &&
           FiniteLayer(mesh.FacesNormal(), mesh.FacesVerticesCount().Count()) &&
           SoupDoctor::Inspect(mesh).IsClean();
}

/**
 * @brief Audits all optional domains before handing geometry to the solid inspector.
 * @param mesh Rest or posed candidate.
 * @return True for a closed, embedded, correctly oriented mesh.
 */
bool Safe(const Soup& mesh) {
    const auto vertices = mesh.Vertices().Count(), faces = mesh.FacesVerticesCount().Count();
    return vertices > 0 && vertices <= UINT32_MAX && faces > 0 &&
           FiniteLayer(mesh.Vertices(), vertices) && FiniteLayer(mesh.VerticesColor(), vertices) &&
           FiniteLayer(mesh.VerticesUv(), vertices) &&
           FiniteLayer(mesh.FacesVerticesUv(), mesh.FacesIndices().Count()) &&
           mesh.IsManifoldSurface(true) && SafePreview(mesh);
}

/**
 * @brief Rebuilds derived normal layers only when present before the move.
 * @param mesh Private mesh with edited coordinates.
 */
void RefreshNormals(Soup& mesh) {
    const bool vertices = !mesh.VerticesNormal().Empty(), faces = !mesh.FacesNormal().Empty();
    if (vertices || faces) {
        mesh.CalcFacesNormal();
        if (vertices) {
            mesh.CalcVerticesNormal();
        }
        if (!faces) {
            mesh.FacesNormal().Clear();
        }
    }
}

/**
 * @brief Preserves explicit zero memberships while enforcing a partition of unity.
 * @param row Unsorted sparse contributions.
 * @param count Bound armature size.
 * @return True for a row supported by at least one valid bone.
 */
bool Normalize(Weights& row, size_t count) {
    std::ranges::sort(row, {}, &Influence::bone_);
    double total = 0;
    BoneId last  = kNoBone;
    for (const auto& entry : row) {
        if (entry.bone_ >= count || entry.bone_ == last ||
            !(entry.weight_ >= 0 && entry.weight_ <= 1)) {
            return false;
        }
        last = entry.bone_;
        total += entry.weight_;
    }
    if (!(total > 0)) {
        return false;
    }
    for (auto& entry : row) {
        entry.weight_ /= total;
    }
    return true;
}

}
