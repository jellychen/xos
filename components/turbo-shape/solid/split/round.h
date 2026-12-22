/**
 * @file round.h
 * @brief Declares axis-normal cuts of exact round solids.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SPLIT_ROUND_H
#define TS_SOLID_SPLIT_ROUND_H

#include "body-parts.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Splits a complete two-chart round body at constant height.
 * @param body Input solid.
 * @param tool Oriented plane.
 * @param missed True only for a valid axial plane outside or on the end caps.
 * @return Two exact solids or no value outside the supported chart arrangement.
 */
[[nodiscard]] std::optional<BodyParts>
SplitRound(const Body& body, const PlaneForm& tool, bool& missed);

}

#endif
