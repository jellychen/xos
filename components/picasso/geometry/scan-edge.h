/**
 * @file scan-edge.h
 * @brief Incremental crossing state for the binary scan converter.
 */

#ifndef XOS_PICASSO_GEOMETRY_SCAN_EDGE_H
#define XOS_PICASSO_GEOMETRY_SCAN_EDGE_H

namespace XOS::Picasso::Detail {

/**
 * @brief Holds the current intersection and one-row increment of a nonhorizontal edge.
 */
struct ScanEdge {
    /**
     * @brief First visible row touched by the edge.
     */
    int first_;

    /**
     * @brief Exclusive last visible row.
     */
    int end_;

    /**
     * @brief Current x intersection in 1/256 pixel units rounded down.
     */
    int x_;

    /**
     * @brief Positive fractional denominator in subpixel units.
     */
    int height_;

    /**
     * @brief Current positive remainder smaller than height.
     */
    int remainder_;

    /**
     * @brief Integral one-row step, zero for an edge active on just one row.
     */
    int step_;

    /**
     * @brief Positive remainder of the one-row increment.
     */
    int fraction_;

    /**
     * @brief Signed winding contribution in increasing x order.
     */
    int winding_;
};

}

#endif
