/**
 * @file grid-fill.h
 * @brief Grid fill for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_FACE_GRID_FILL_H
#define TS_SURFACE_OPERATOR_FACE_GRID_FILL_H

#include "surface/mesh.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Applies the grid fill face operation to the current selection.
 * @param mesh Surface mesh borrowed for the operation.
 * @param face Face to process.
 * @return True if the requested operation succeeds.
 */
[[nodiscard]] bool GridFillFace(Mesh* mesh, Face face);

}

#endif
