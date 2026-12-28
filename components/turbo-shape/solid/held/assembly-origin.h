/**
 * @file assembly-origin.h
 * @brief Identifies a source entity of a one-body modelling step.
 * @details C++20 adaptation of SolidCraft and SolidCore. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_ASSEMBLY_ORIGIN_H
#define TS_SOLID_HELD_ASSEMBLY_ORIGIN_H

#include <compare>
#include <cstdint>

namespace XOS::TS::Solid {

/**
 * @brief An origin in the single input body, profile or end-cap pair.
 */
struct AssemblyOrigin {
    /**
     * @brief Original face, profile segment, cap, replaced edge or offset face.
     */
    enum class Kind : std::uint8_t {
        FACE,
        PROFILE,
        CAP,
        EDGE,
        OFFSET
    };

    /**
     * @brief Origin type and source index. Caps use zero for start and one for end.
     */
    Kind          kind_;
    std::uint32_t index_;

    /**
     * @brief Compares sides in canonical variant order, then by identifier.
     * @param other Second origin.
     * @return Lexicographic order.
     */
    auto operator<=>(const AssemblyOrigin& other) const = default;
};

}

#endif
