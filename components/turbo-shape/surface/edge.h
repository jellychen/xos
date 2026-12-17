/**
 * @file edge.h
 * @brief Identifies a edge in one surface mesh.
 */

#ifndef TS_SURFACE_EDGE_H
#define TS_SURFACE_EDGE_H

#include "handle.h"

namespace XOS::TS::Surface {

/**
 * @brief Identifies an undirected edge in a surface mesh.
 */
class Edge : public Handle {
public:

    using Handle::Handle;
};

/**
 * @brief Writes a representation to the output stream.
 * @param output Destination for computed values.
 * @param handle Handle.
 * @return The same stream for chained operations.
 */
inline std::ostream& operator<<(std::ostream& output, Edge handle) {
    return output << 'e' << handle.Index();
}

}

#endif
