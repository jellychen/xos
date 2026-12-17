/**
 * @file face-connectivity.h
 * @brief Connectivity record stored in the face property pages.
 */

#ifndef TS_SURFACE_FACE_CONNECTIVITY_H
#define TS_SURFACE_FACE_CONNECTIVITY_H

#include "mesh-property.h"

namespace XOS::TS::Surface {

namespace Detail {

/**
 * @brief Face connectivity for halfedge connectivity.
 */
struct FaceConnectivity {
    /**
     * @brief Directed edge associated with this record.
     */
    Halfedge halfedge_;

    /**
     * @brief Tests the two values for equality.
     * @return True if the compared values are equal.
     */
    bool operator==(const FaceConnectivity&) const = default;
};
}

}

#endif
