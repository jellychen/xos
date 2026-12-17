/**
 * @file face.h
 * @brief Identifies a face in one surface mesh.
 */

#ifndef TS_SURFACE_FACE_H
#define TS_SURFACE_FACE_H

#include "handle.h"

namespace XOS::TS::Surface {

/**
 * @brief Identifies a polygon in a surface mesh.
 */
class Face : public Handle {
public:

    using Handle::Handle;
};

/**
 * @brief Writes a representation to the output stream.
 * @param output Destination for computed values.
 * @param handle Handle.
 * @return The same stream for chained operations.
 */
inline std::ostream& operator<<(std::ostream& output, Face handle) {
    return output << 'f' << handle.Index();
}

}

#endif
