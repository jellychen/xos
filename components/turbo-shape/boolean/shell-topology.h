/**
 * @file shell-topology.h
 * @brief Resolves coincident solid boundaries into closed oriented vertex fans.
 */

#ifndef TS_BOOLEAN_SHELL_TOPOLOGY_H
#define TS_BOOLEAN_SHELL_TOPOLOGY_H

#include "boundary.h"

namespace XOS::TS::Detail {

/**
 * @brief Pairs opposite halfedges across material sectors and separates disjoint fans.
 * @param mesh Unpublished boundary with geometrically welded intersection points.
 * @throws std::domain_error If there is an open edge or inconsistent winding.
 */
void CloseShell(Boundary& mesh);

}

#endif
