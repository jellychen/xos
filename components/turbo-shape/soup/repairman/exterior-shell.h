/**
 * @file exterior-shell.h
 * @brief Extracts an exterior manifold from a triangle soup with gaps or overlapping faces.
 */

#ifndef TS_SOUP_REPAIRMAN_EXTERIOR_SHELL_H
#define TS_SOUP_REPAIRMAN_EXTERIOR_SHELL_H

#include "boolean/boundary.h"
#include "bvh/triangle-projector.h"

namespace XOS::TS::Detail {

/**
 * @brief Builds the exposed boundary of the occupied octree leaves.
 * @param source Source geometry or buffer.
 * @return Exterior shell.
 */
[[nodiscard]] Boundary ExteriorShell(const TriangleProjector& source);

/**
 * @brief Projects the shell.
 * @param source Source geometry or buffer.
 * @param shell Shell.
 */
void ProjectShell(const TriangleProjector& source, Boundary& shell);

}

#endif
