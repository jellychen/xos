/**
 * @file boolean-cage.h
 * @brief Repairs unstable diagonals only on freshly clipped and inspected polygons.
 */

#ifndef TS_SURFACE_BOOLEAN_BOOLEAN_CAGE_H
#define TS_SURFACE_BOOLEAN_BOOLEAN_CAGE_H

#include "boolean-map.h"
#include "surface/doctor/report.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface::Detail {

/**
 * @brief Replaces sliver ears at reported contacts without moving or dropping any cut point.
 * @param mesh Closed candidate with a complete geometric audit.
 * @param mapping Local source records extended for each inserted diagonal.
 * @param audit Initial inspection of the rounded clipping output.
 * @return True only for a clean candidate after rechecking each topology change.
 */
[[nodiscard]] bool StabilizeClipping(Mesh& mesh, BooleanMap& mapping, Doctor::Report audit);

}

#endif
