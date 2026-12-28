/**
 * @file node.h
 * @brief Defines a rectangular cross section at one skeleton vertex.
 */

#ifndef TS_SKIN_NODE_H
#define TS_SKIN_NODE_H

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Skin {

/**
 * @brief Stores the position and two independent positive half widths in model units.
 */
struct Node {
    /**
     * @brief Center of the section.
     */
    glm::dvec3 position_;

    /**
     * @brief Half widths along the transported local X and Y axes.
     */
    glm::dvec2 radius_;
};

}

#endif
