/**
 * @file face-property.h
 * @brief Selects groups of zero-thickness surface and volume integrals.
 * @details Matches SmPrecisePropertyFlags in NVIDIA USD BRep. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_FACE_PROPERTY_H
#define TS_SOLID_QUERY_FACE_PROPERTY_H

namespace XOS::TS::Solid {

/**
 * @brief Independent property groups for one adaptive integration.
 * @details Combine AREA and AREA_FIRST_MOMENTS for surface centroid calculations.
 */
enum class FaceProperty : unsigned {
    /**
     * @brief Surface area.
     */
    AREA = 0x01,

    /**
     * @brief Three first moments of area.
     */
    AREA_FIRST_MOMENTS = 0x02,

    /**
     * @brief Area squares, products and moments of inertia.
     */
    AREA_SECOND_MOMENTS = 0x04,

    /**
     * @brief Signed volume contribution through Z flux.
     */
    VOLUME = 0x08,

    /**
     * @brief Three first moments of volume.
     */
    VOLUME_FIRST_MOMENTS = 0x10,

    /**
     * @brief Volume squares, products and moments of inertia.
     */
    VOLUME_SECOND_MOMENTS = 0x20,

    /**
     * @brief All 26 output components.
     */
    ALL = 0x3f
};

/**
 * @brief Combines property groups without adding dependent outputs.
 * @param a First group or selection.
 * @param b Additional group or selection.
 * @return Union of the requested groups.
 */
[[nodiscard]] constexpr FaceProperty operator|(FaceProperty a, FaceProperty b) noexcept {
    return static_cast<FaceProperty>(static_cast<unsigned>(a) | static_cast<unsigned>(b));
}

}

#endif
