/**
 * @file access-accelerator.cc
 * @brief Access accelerator for halfedge mesh.
 */

#include "access-accelerator.h"

#include "mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Initializes the access accelerator from the supplied parameters.
 * @param mesh Surface mesh borrowed for the operation.
 * @throws std::invalid_argument AccessAccelerator mesh is invalid.
 */
AccessAccelerator::AccessAccelerator(Mesh* mesh) {
    if (nullptr == mesh) {
        throw std::invalid_argument("AccessAccelerator mesh is invalid");
    }
    mesh_ = mesh;
}

/**
 * @brief Builds the access accelerator from the current inputs.
 */
void AccessAccelerator::Build() {
    AccessAccelerator::Build(mesh_);
}

/**
 * @brief Releases the currently held resources.
 */
void AccessAccelerator::Release() {
    AccessAccelerator::Release(mesh_);
}

/**
 * @brief Builds the access accelerator from the current inputs.
 * @param mesh Surface mesh borrowed for the operation.
 */
void AccessAccelerator::Build(Mesh* mesh) {
    assert(mesh);
    mesh->vpoint_.BuildAccessAccelerator();
    mesh->hprops_.BuildAccessAccelerator();
    mesh->eprops_.BuildAccessAccelerator();
    mesh->fprops_.BuildAccessAccelerator();
}

/**
 * @brief Releases the currently held resources.
 * @param mesh Surface mesh borrowed for the operation.
 */
void AccessAccelerator::Release(Mesh* mesh) {
    assert(mesh);
    mesh->vpoint_.ReleaseAccessAccelerator();
    mesh->hprops_.ReleaseAccessAccelerator();
    mesh->eprops_.ReleaseAccessAccelerator();
    mesh->fprops_.ReleaseAccessAccelerator();
}

}
