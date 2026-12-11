/**
 * @file trapezoid.h
 * @brief Internal output of the path band sweep.
 */

#ifndef XOS_PICASSO_GEOMETRY_TRAPEZOID_H
#define XOS_PICASSO_GEOMETRY_TRAPEZOID_H

namespace XOS::Picasso::Detail {

/**
 * @brief A filled interval with linearly varying horizontal endpoints.
 */
struct Trapezoid {
    /**
     * @brief Upper band boundary in path units.
     */
    double top_;

    /**
     * @brief Lower band boundary in path units.
     */
    double bottom_;

    /**
     * @brief Left boundary position at the top of the band.
     */
    double top_left_;

    /**
     * @brief Right boundary position at the top of the band.
     */
    double top_right_;

    /**
     * @brief Left boundary position at the bottom of the band.
     */
    double bottom_left_;

    /**
     * @brief Right boundary position at the bottom of the band.
     */
    double bottom_right_;
};

}

#endif
