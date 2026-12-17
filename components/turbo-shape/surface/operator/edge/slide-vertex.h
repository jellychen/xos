/**
 * @file slide-vertex.h
 * @brief Slide vertex used by op drift.
 */

#ifndef TS_SURFACE_OPERATOR_EDGE_SLIDE_VERTEX_H
#define TS_SURFACE_OPERATOR_EDGE_SLIDE_VERTEX_H

#include "op.h"

namespace XOS::TS::Surface::EdgeOps::Detail {

/**
 * @brief Slide vertex for edge editing.
 */
struct SlideVertex {
    /**
     * @brief Vertex associated with this record.
     */
    Vertex vertex_;

    /**
     * @brief Initial position or range boundary.
     */
    glm::vec3 start_ = glm::vec3(0.0F);

    /**
     * @brief Side 0.
     */
    glm::vec3 side_0_ = glm::vec3(0.0F);

    /**
     * @brief Side 1.
     */
    glm::vec3 side_1_ = glm::vec3(0.0F);
};
}

#endif
