/**
 * @file prepared-paths.h
 * @brief Preserves endpoint ownership after pipe network cleanup.
 * @details Adapted from SolidCore form_pipe. See solid/NOTICE.
 */

#ifndef TS_SOLID_PIPE_PREPARED_PATHS_H
#define TS_SOLID_PIPE_PREPARED_PATHS_H

#include <array>
#include <cstddef>
#include <vector>

#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Cleaned paths and their shared terminal locations.
 */
struct PreparedPaths {
    /**
     * @brief Sampled chains in source order with snapped terminal positions.
     */
    std::vector<std::vector<glm::dvec3>> paths_;

    /**
     * @brief Distinct terminal positions in order of discovery.
     */
    std::vector<glm::dvec3> nodes_;

    /**
     * @brief Start and end node indices for each chain.
     */
    std::vector<std::array<std::size_t, 2>> ends_;
};

}

#endif
