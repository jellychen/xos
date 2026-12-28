/**
 * @file loft-walls.h
 * @brief Holds a checked rectangular array of interpolated faces before stitching.
 */

#ifndef TS_SOLID_HELD_LOFT_WALLS_H
#define TS_SOLID_HELD_LOFT_WALLS_H

#include "loft-profile.h"
#include "solid/surface/surface.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Staging area for the faces and source mapping of one connected strip.
 */
struct LoftWalls {
    /**
     * @brief Faces in section order for each interval of travel.
     */
    std::vector<Surface> faces_;

    /**
     * @brief Sketch segment starting each column, in the first section's original order.
     */
    std::vector<unsigned> sources_;

    /**
     * @brief Whether the first and last rail coincide, and maximum permitted seam error.
     */
    bool   closed_    = false;
    double tolerance_ = 0.;

    /**
     * @brief Fits one shared tensor, certifies its sections and extracts the wall rectangles.
     * @param sections Ordered sketch profiles.
     * @param degree Requested degree along U.
     * @return True if the entire support can be published.
     */
    [[nodiscard]] bool Build(std::span<const LoftProfile> sections, unsigned degree);
};

}

#endif
