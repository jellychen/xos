/**
 * @file point-cloud.h
 * @brief Owns scan positions and aligned point properties in source coordinates.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_POINT_CLOUD_H
#define TS_SOLID_IO_POINT_CLOUD_H

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Standalone scan with one row per point and optional per-point channels.
 * @details Empty channels are absent. Populated channels must match the position count.
 */
struct PointCloud {
    /**
     * @brief Original coordinates, retained in double precision without translation.
     */
    std::vector<glm::dvec3> positions_;

    /**
     * @brief Optional red, green and blue bytes per point.
     */
    std::vector<std::array<std::uint8_t, 3>> colors_;

    /**
     * @brief Scalar scan properties such as intensity, indexed by the source field name.
     */
    std::map<std::string, std::vector<double>, std::less<>> attributes_;

    /**
     * @brief Checks for any data, including orphaned attributes.
     * @return True when no scan information would be lost on conversion.
     */
    [[nodiscard]] bool Empty() const noexcept {
        return positions_.empty() && colors_.empty() && attributes_.empty();
    }
};

}

#endif
