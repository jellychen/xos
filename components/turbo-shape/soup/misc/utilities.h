/**
 * @file utilities.h
 * @brief Utilities for polygon soup.
 */

#ifndef TS_SOUP_MISC_UTILITIES_H
#define TS_SOUP_MISC_UTILITIES_H

#include "base/require.h"
#include "base/math/vector.h"
#include "base/math/spatial/aabb/box.h"

namespace XOS::TS {

class Soup;

/**
 * @brief Soup utilities for polygon soup.
 */
class SoupUtilities {
public:

    /**
     * @brief Computes the axis-aligned extent of the supplied positions.
     * @param soup Polygon soup borrowed for the operation.
     * @return Bounds.
     */
    static XOS::TS::Math3D::AABB::Box Bounds(const Soup* soup);

    /**
     * @brief Computes the center of the geometry.
     * @param soup Polygon soup borrowed for the operation.
     * @param p Vector in the active coordinate frame.
     * @param onlyOnFacesVertex Flag controlling only on faces vertex.
     * @return True if the requested operation succeeds.
     */
    static bool Center(const Soup* soup, glm::vec3* p, bool onlyOnFacesVertex = true);

    /**
     * @brief Finds both extremes of the edge length distribution.
     * @param soup Polygon soup borrowed for the operation.
     * @param min Min.
     * @param max Max.
     * @return True if the requested operation succeeds.
     */
    static bool MinMaxEdgeLength(const Soup* soup, float* min, float* max);
};

}

#endif
