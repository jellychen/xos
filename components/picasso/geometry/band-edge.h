/**
 * @file band-edge.h
 * @brief Compact winding record shared by analytic coverage and the band sweep.
 */

#ifndef XOS_PICASSO_GEOMETRY_BAND_EDGE_H
#define XOS_PICASSO_GEOMETRY_BAND_EDGE_H

#include "point.h"

namespace XOS::Picasso::Detail {

/**
 * @brief A directed nonhorizontal edge normalized to increasing y.
 */
struct BandEdge {
    /**
     * @brief Endpoint at the smaller vertical coordinate.
     */
    Point top_;

    /**
     * @brief Endpoint at the larger vertical coordinate.
     */
    Point bottom_;

    /**
     * @brief Signed winding contribution of a left-to-right crossing.
     */
    int winding_;

    /**
     * @brief Index of the path the edge belongs to.
     */
    unsigned operand_;
};

}

#endif
