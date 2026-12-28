/**
 * @file swept-cage.h
 * @brief Stores a tube and the data needed to join its ends.
 * @details Adapted from SolidCore form_pipe. See solid/NOTICE.
 */

#ifndef TS_SOLID_PIPE_SWEPT_CAGE_H
#define TS_SOLID_PIPE_SWEPT_CAGE_H

#include "cage-piece.h"

namespace XOS::TS::Solid {

/**
 * @brief Tube control mesh with forward tangents at its terminal rings.
 */
struct SweptCage {
    /**
     * @brief Standalone control mesh with indices starting at zero.
     */
    CagePiece cage_;

    /**
     * @brief Ordered control indices on the first and last sampled sections.
     */
    std::array<std::vector<std::size_t>, 2> ends_;

    /**
     * @brief Forward unit directions of the first and last frames.
     */
    std::array<glm::dvec3, 2> tangents_;
};

}

#endif
