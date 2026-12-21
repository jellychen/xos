/**
 * @file edge-datum.h
 * @brief Describes linear and circular datum candidates for a native edge.
 * @details C++20 adaptation of NVIDIA SMLib and SolidCore edge queries. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_EDGE_DATUM_H
#define TS_SOLID_TOPO_EDGE_DATUM_H

#include "solid/datum/path.h"

namespace XOS::TS::Solid {

/**
 * @brief Datum query result. Both entries may be absent for a general spline.
 */
struct EdgeDatum {
    /**
     * @brief Oriented supporting line when the control polygon passes the straightness test.
     */
    std::optional<DatumLine> line_;

    /**
     * @brief Center, oriented unit axis and radius for a recognized circular edge.
     */
    std::optional<DatumCircle> circle_;
};

}

#endif
