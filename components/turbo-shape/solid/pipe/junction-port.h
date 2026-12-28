/**
 * @file junction-port.h
 * @brief Describes an existing rim for a pipe junction.
 * @details Adapted from SolidCore form_pipe. See solid/NOTICE.
 */

#ifndef TS_SOLID_PIPE_JUNCTION_PORT_H
#define TS_SOLID_PIPE_JUNCTION_PORT_H

#include <cstddef>
#include <span>

#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief One branch rim and its placement about a junction center.
 */
struct JunctionPort {
    /**
     * @brief Direction away from the junction.
     */
    glm::dvec3 direction_;

    /**
     * @brief Distinct control indices borrowed for the duration of Junction.
     */
    std::span<const std::size_t> ring_;

    /**
     * @brief Tube radius in model units.
     */
    double radius_;

    /**
     * @brief Whether to map the ring in decreasing index order.
     */
    bool reverse_;
};

}

#endif
