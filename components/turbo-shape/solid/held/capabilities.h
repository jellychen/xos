/**
 * @file capabilities.h
 * @brief Describes continuity requests that a retained construction can honor.
 * @details C++20 adaptation of the SolidCraft kernel interface. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_CAPABILITIES_H
#define TS_SOLID_HELD_CAPABILITIES_H

#include <cstdint>

namespace XOS::TS::Solid {

/**
 * @brief Selects the seam whose continuity a caller wants to constrain.
 */
enum class Construction : std::uint8_t {
    /**
     * @brief Surface filling a loop of existing edges.
     */
    PATCH,

    /**
     * @brief Transition surface between boundary curves.
     */
    BRIDGE,

    /**
     * @brief Surface interpolating two crossing families of curves.
     */
    NETWORK,

    /**
     * @brief Alignment of one surface with a target across their seam.
     */
    MATCH,

    /**
     * @brief Connecting curve with prescribed endpoint contact.
     */
    BLEND_CURVE,

    /**
     * @brief Contact between a fillet strip and its supporting faces.
     */
    FILLET,

    /**
     * @brief Junction of three or more fillet strips.
     */
    FILLET_CORNER,

    /**
     * @brief Continuation of a surface across a selected boundary.
     */
    EXTEND,

    /**
     * @brief Contact of a loft with its first and last sections.
     */
    LOFT_ENDS
};

/**
 * @brief Orders geometric contact from a shared position to fourth order.
 */
enum class Continuity : std::uint8_t {
    /**
     * @brief The two sides meet in position.
     */
    G0,

    /**
     * @brief The tangent lines or tangent planes agree.
     */
    G1,

    /**
     * @brief Normal curvature also agrees.
     */
    G2,

    /**
     * @brief Curvature variation agrees through its first derivative.
     */
    G3,

    /**
     * @brief Curvature variation agrees through its second derivative.
     */
    G4
};

/**
 * @brief Reports an inclusive interval of supported orders for one native construction.
 */
struct ContinuityRange {
    /**
     * @brief First order available for the construction.
     */
    Continuity lowest_ = Continuity::G0;

    /**
     * @brief Last order available for the construction.
     */
    Continuity highest_ = Continuity::G0;

    /**
     * @brief Tests the requested order without silently lowering it.
     * @param order Geometric continuity requested by the caller.
     * @return True when the order is within the inclusive supported range.
     */
    [[nodiscard]] constexpr bool Builds(Continuity order) const noexcept {
        return lowest_ <= order && order <= highest_;
    }
};

}

#endif
