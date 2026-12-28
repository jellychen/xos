/**
 * @file round-profile.h
 * @brief Recognizes complete two-chart bodies with linear radius laws.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_ROUND_PROFILE_H
#define TS_SOLID_TOPO_ROUND_PROFILE_H

#include "body.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Borrowed linear radius laws of the outside and optional bore of a complete turn.
 * @details Returned by ReadRoundProfile. Keep the source snapshot alive while reading them.
 */
struct RoundProfile {
    /**
     * @brief Exterior support and optional concentric cylindrical bore.
     */
    const AxialForm* outer_;
    const AxialForm* inner_;
};

/**
 * @brief Recognizes two regular half-turn charts on every wall with planar end caps.
 * @param body Input snapshot whose surfaces own the returned support records.
 * @return Borrowed radius laws or no value for an unsupported chart arrangement.
 */
[[nodiscard]] std::optional<RoundProfile> ReadRoundProfile(const Body& body) noexcept;

/**
 * @brief Reads split linear profiles and canonical periodic cylinders or straight tubes.
 * @details Periodic shells use bottom, exterior, top, optional bore face order. Calls
 * that require two half walls must continue to use ReadRoundProfile.
 * @param body Solid retaining any returned support records.
 * @return Borrowed support pair or no value on unsupported incidence or geometry.
 */
[[nodiscard]] std::optional<RoundProfile> ReadCompleteRoundProfile(const Body& body) noexcept;

/**
 * @brief Identifies a physical cap junction on a recognized straight round wall.
 * @param body Complete turn verified by ReadCompleteRoundProfile.
 * @param edge Edge index in this snapshot.
 * @return Inner base, outer base, outer top or inner top as 0 to 3. Seams return 4.
 */
[[nodiscard]] unsigned RoundRim(const Body& body, std::size_t edge) noexcept;

}

#endif
