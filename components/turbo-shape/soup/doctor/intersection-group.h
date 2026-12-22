/**
 * @file intersection-group.h
 * @brief Groups connected contacts by original Soup face number.
 */

#ifndef TS_SOUP_DOCTOR_INTERSECTION_GROUP_H
#define TS_SOUP_DOCTOR_INTERSECTION_GROUP_H

#include <array>
#include <cstdint>
#include <vector>

namespace XOS::TS::SoupDoctor {

/**
 * @brief Contact region in the inspected version. A face can participate in several regions.
 */
struct IntersectionGroup {
    /**
     * @brief Unique source polygons in ascending order.
     */
    std::vector<uint32_t> faces_;

    /**
     * @brief Contact pairs, including equal indices for a crossing within a polygon.
     */
    std::vector<std::array<uint32_t, 2>> pairs_;
};

}

#endif
