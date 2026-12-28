/**
 * @file assembly-use.h
 * @brief Defines one directed occurrence of a straight edge.
 * @details C++20 adaptation of SolidCraft and SolidCore. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_ASSEMBLY_USE_H
#define TS_SOLID_HELD_ASSEMBLY_USE_H

#include <array>
#include <cstdint>
#include <optional>
#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Refers to an editable edge in the outward walk around a face.
 */
struct AssemblyUse {
    /**
     * @brief Edge number and whether the loop follows increasing edge parameters.
     */
    std::uint32_t edge_;
    bool          forward_ = true;

    /**
     * @brief Optional linear trim endpoints in increasing edge order, even on reverse uses.
     */
    std::optional<std::array<glm::dvec2, 2>> given_{};
};

}

#endif
