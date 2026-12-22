/**
 * @file polygon.h
 * @brief Retains the source boundary of each polygon fragment.
 */

#ifndef TS_SOUP_DOCTOR_POLYGON_H
#define TS_SOUP_DOCTOR_POLYGON_H

#include <cstdint>
#include <memory_resource>
#include <vector>

namespace XOS::TS::SoupDoctor::Detail {

using Ring = std::pmr::vector<uint32_t>;

/**
 * @brief One simple face. New hole caps have no source owner.
 */
struct Polygon {
    /**
     * @brief Index into the source polygon map, or UINT32_MAX for new caps.
     */
    uint32_t owner_ = UINT32_MAX;

    /**
     * @brief Ordered point indices, without a repeated closing corner.
     */
    Ring ring_;
};

}

#endif
