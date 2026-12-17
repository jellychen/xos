/**
 * @file shells.h
 * @brief Connected components of a previously validated closed surface.
 */

#ifndef TS_SURFACE_DOCTOR_SHELLS_H
#define TS_SURFACE_DOCTOR_SHELLS_H

#include "base/math/spatial/aabb/bounds.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface::Doctor::Detail {

/**
 * @brief Oriented face components with labels indexed by original face slots.
 */
struct Shells {
    /**
     * @brief Per-face component index. Deleted slots have no assigned component.
     */
    std::vector<size_t> labels_;

    /**
     * @brief Face handles, axis-aligned limits and signed volumes for each component.
     */
    std::vector<std::vector<Face>>       faces_;
    std::vector<XOS::TS::Detail::Bounds> bounds_;
    std::vector<double>                  volumes_;

    /**
     * @brief Floods through twin faces and sums signed tetrahedra in local coordinates.
     * @param mesh Closed manifold with checked connectivity.
     */
    explicit Shells(const Mesh& mesh);
};

}

#endif
