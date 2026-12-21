/**
 * @file occurrence.h
 * @brief Places a shared part in its parent's local coordinate system.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_ASM_OCCURRENCE_H
#define TS_SOLID_ASM_OCCURRENCE_H

#include <cstddef>
#include <string>
#include <glm/mat4x4.hpp>

namespace XOS::TS::Solid {

/**
 * @brief One use of a part or subassembly. Multiple uses share the same definition.
 */
struct Occurrence {
    /**
     * @brief Index in the owning assembly and child-to-parent map for column vectors.
     * Translation is measured in millimeters.
     */
    std::size_t part_ = 0;
    glm::dmat4  transform_{1.};

    /**
     * @brief Local occurrence identifier, independent of the part name.
     */
    std::string name_;
};

}

#endif
