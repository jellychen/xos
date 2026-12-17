/**
 * @file op-delete.cc
 * @brief Validates and removes one selected face patch on a private mesh version.
 */

#include "op.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Removes the selected patch without creating pinched boundaries.
 * @param face Face to process.
 * @return False for stale handles or invalid results, leaving the mesh unchanged.
 */
bool OP::Delete(const Face face) {
    return Delete(&face, 1);
}

/**
 * @brief Removes the selected patch without creating pinched boundaries.
 * @param faces Faces participating in the operation.
 * @param count Number of entries to process.
 * @return False for stale handles or invalid results, leaving the mesh unchanged.
 */
bool OP::Delete(const Face* faces, size_t count) {
    if (!mesh_ || !faces || count == 0) {
        return false;
    }

    return mesh_->TryDeleteFaces({faces, count});
}

}
