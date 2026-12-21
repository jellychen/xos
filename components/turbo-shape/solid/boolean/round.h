/**
 * @file round.h
 * @brief Declares set operations on exact coaxial solids.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_BOOLEAN_ROUND_H
#define TS_SOLID_BOOLEAN_ROUND_H

#include "boolean.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Applies a boolean in a shared meridian plane and revolves its material.
 * @param a First body.
 * @param b Second body.
 * @param op Boolean selection.
 * @return Owned components or no value for unsupported supports or a failed reconstruction.
 */
[[nodiscard]] std::optional<std::vector<Body>>
RoundBoolean(const Body& a, const Body& b, BoolOp op);

}

#endif
