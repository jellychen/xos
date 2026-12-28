/**
 * @file extracted-faces.h
 * @brief Route a face copy to object insertion instead of source mesh replacement.
 */
#ifndef APP_SR3D_EVENT_EXTRACTED_FACES_H
#define APP_SR3D_EVENT_EXTRACTED_FACES_H

#include "topology.h"

namespace XOS::Sr3d::Detail {

/** @brief Evaluated face patch belonging to one mesh transaction. */
struct ExtractedFaces {
    MeshReady result_;
};

}
#endif
