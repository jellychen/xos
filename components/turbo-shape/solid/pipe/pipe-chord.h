/**
 * @file pipe-chord.h
 * @brief Supplies a branch direction and diameter.
 * @details Adapted from SolidCore form_pipe. See solid/NOTICE.
 */

#ifndef TS_SOLID_PIPE_PIPE_CHORD_H
#define TS_SOLID_PIPE_PIPE_CHORD_H

#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Two terminal samples in order away from a junction and their diameter.
 */
struct PipeChord {
    /**
     * @brief Terminal position and next centerline sample.
     */
    glm::dvec3 start_, next_;

    /**
     * @brief Tube diameter in model units.
     */
    double diameter_;
};

}

#endif
