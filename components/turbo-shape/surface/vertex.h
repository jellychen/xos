/**
 * @file vertex.h
 * @brief Identifies a vertex in one surface mesh.
 */

#ifndef TS_SURFACE_VERTEX_H
#define TS_SURFACE_VERTEX_H

#include "handle.h"

namespace XOS::TS::Surface {

/**
 * @brief Identifies a vertex in a surface mesh.
 */
class Vertex : public Handle {
public:

    using Handle::Handle;
};

/**
 * @brief Writes a representation to the output stream.
 * @param output Destination for computed values.
 * @param handle Handle.
 * @return The same stream for chained operations.
 */
inline std::ostream& operator<<(std::ostream& output, Vertex handle) {
    return output << 'v' << handle.Index();
}

}

#endif
