/**
 * @file face-parts.h
 * @brief Reports subdivisions of selected boundary faces.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SPLIT_FACE_PARTS_H
#define TS_SOLID_SPLIT_FACE_PARTS_H

#include "solid/topo/body.h"

namespace XOS::TS::Solid {

/**
 * @brief Owned result of imprinting one or more planes on selected faces of one solid.
 */
struct FaceParts {
    /**
     * @brief Closed solid with shared edges along the new seams.
     */
    Body body_;

    /**
     * @brief Additional face counts in selection order, including zeros for missed faces.
     */
    std::vector<std::size_t> added_;

    /**
     * @brief First output face per selection. Its pieces occupy one plus added_ consecutive slots.
     */
    std::vector<std::size_t> first_;
};

}

#endif
