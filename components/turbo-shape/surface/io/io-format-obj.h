/**
 * @file io-format-obj.h
 * @brief Io format obj for halfedge mesh.
 */

#ifndef TS_SURFACE_IO_IO_FORMAT_OBJ_H
#define TS_SURFACE_IO_IO_FORMAT_OBJ_H

#include "base/require.h"
#include "surface/types.h"
#include "surface/mesh.h"
#include "io-flags.h"

namespace XOS::TS::Surface {

/**
 * @brief Performs the obj reader step for halfedge connectivity.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param file Path of the file to process.
 */
void ObjReader(Mesh& mesh, const std::filesystem::path& file);

/**
 * @brief Performs the obj writer step for halfedge connectivity.
 * @param mesh Read-only surface mesh.
 * @param file Path of the file to process.
 * @param flags Flags selecting the requested behavior.
 */
void ObjWriter(const Mesh& mesh, const std::filesystem::path& file, const IOFlags& flags);

}

#endif
