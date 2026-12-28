/**
 * @file surface-edit.h
 * @brief Bridges optional halfedge operations to a versioned rig binding.
 */

#ifndef TS_RIG_TRANSFER_SURFACE_EDIT_H
#define TS_RIG_TRANSFER_SURFACE_EDIT_H

#include "rig/session.h"
#include "surface/mesh.h"

namespace XOS::TS::Rig {

/**
 * @brief Creates an independent editable rest mesh with a logical source property.
 * @param session Bound rig retaining the source mesh.
 * @return Editable halfedge mesh or null when the rest geometry cannot be converted.
 * @details The caller may run multiple supported operations on this mesh. CommitSurface
 * rejects missing or stale source records. Geometry operators do not depend on Rig.
 */
[[nodiscard]] std::shared_ptr<Surface::Mesh> OpenSurface(const Session& session);

/**
 * @brief Transfers an edited control cage and all its stencils in one history step.
 * @param session Original binding, unchanged on failure.
 * @param mesh Edited mesh originating at OpenSurface, borrowed until return.
 * @return Failure when provenance is missing, invalid or obsolete.
 */
[[nodiscard]] Result CommitSurface(Session& session, const Surface::Mesh& mesh);

}

#endif
