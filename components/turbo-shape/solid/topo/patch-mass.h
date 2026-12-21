/**
 * @file patch-mass.h
 * @brief Retains the extra integrals obtained while measuring curved shells.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_PATCH_MASS_H
#define TS_SOLID_TOPO_PATCH_MASS_H

#include <vector>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Centroidal second moments and exact-support area estimates for one immutable shell.
 * @details Planar snapshots integrate their polygons directly on demand and need no cache.
 */
struct PatchMass {
    /**
     * @brief Integrals of x², y², z² and yz, zx, xy in the centroid frame at unit density.
     */
    glm::dvec3 squares_{}, products_{};

    /**
     * @brief Signed loops combined per trimmed face in shell order, in square model units.
     */
    std::vector<double> areas_;
};
}

}

#endif
