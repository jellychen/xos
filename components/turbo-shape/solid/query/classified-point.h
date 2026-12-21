/**
 * @file classified-point.h
 * @brief Reports a point's material class and optional supporting face.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_CLASSIFIED_POINT_H
#define TS_SOLID_QUERY_CLASSIFIED_POINT_H

#include <cstddef>
#include <optional>

namespace XOS::TS::Solid {

/**
 * @brief Location with respect to material and its boundary tolerance band.
 */
enum class PointClass {
    OUTSIDE,
    INSIDE,
    ON_BOUNDARY
};

/**
 * @brief Result for a successfully classified point on a retained body.
 */
struct ClassifiedPoint {
    /**
     * @brief Region class and a face index only when on the boundary.
     */
    PointClass                 location_;
    std::optional<std::size_t> face_;
};

}

#endif
