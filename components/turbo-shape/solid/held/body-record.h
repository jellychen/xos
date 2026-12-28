/**
 * @file body-record.h
 * @brief Carries exact geometry and incidence across a native kernel boundary.
 * @details C++20 adaptation of SolidCore held geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_BODY_RECORD_H
#define TS_SOLID_HELD_BODY_RECORD_H

#include "solid/topo/boundary.h"

namespace XOS::TS::Solid {

/**
 * @brief Detached canonical incidence with immutable exact support geometry.
 */
struct BodyRecord {
    /**
     * @brief Dense local face, edge and vertex indices in the exported snapshot.
     */
    Boundary shell_;

    /**
     * @brief Per-vertex intersection tolerances in vertex order, at most one model unit.
     */
    std::vector<double> vertex_tolerances_;

    /**
     * @brief Uniform edge zone of a placed solid, zero for original per-edge tolerances.
     */
    double placement_zone_ = 0.;
};

}

#endif
