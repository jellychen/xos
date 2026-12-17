/**
 * @file halfedge.h
 * @brief Identifies a halfedge in one surface mesh.
 */

#ifndef TS_SURFACE_HALFEDGE_H
#define TS_SURFACE_HALFEDGE_H

#include "handle.h"

namespace XOS::TS::Surface {

/**
 * @brief Identifies one directed side of a mesh edge.
 */
class Halfedge : public Handle {
public:

    using Handle::Handle;
};

/**
 * @brief Writes a representation to the output stream.
 * @param output Destination for computed values.
 * @param handle Handle.
 * @return The same stream for chained operations.
 */
inline std::ostream& operator<<(std::ostream& output, Halfedge handle) {
    return output << 'h' << handle.Index();
}

}

#endif
