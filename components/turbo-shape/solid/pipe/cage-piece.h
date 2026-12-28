/**
 * @file cage-piece.h
 * @brief Stores the quadrilateral controls of a pipe feature.
 * @details Adapted from SolidCore form_pipe. See solid/NOTICE.
 */

#ifndef TS_SOLID_PIPE_CAGE_PIECE_H
#define TS_SOLID_PIPE_CAGE_PIECE_H

#include <array>
#include <cstddef>
#include <vector>

#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Control positions and quads to append to an existing cage.
 */
struct CagePiece {
    /**
     * @brief New controls only, in the order of their assigned indices.
     */
    std::vector<glm::dvec3> points_;

    /**
     * @brief Oriented quads in the complete cage, including existing boundary controls.
     */
    std::vector<std::array<std::size_t, 4>> faces_;
};

}

#endif
