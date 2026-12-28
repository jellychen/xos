/**
 * @file roll-cut.h
 * @brief Partitions a box with one full-length quarter roll.
 */

#ifndef TS_SOLID_SPLIT_ROLL_CUT_H
#define TS_SOLID_SPLIT_ROLL_CUT_H

#include "body-parts.h"

namespace XOS::TS::Solid::Detail {

struct RoundedStock;

/**
 * @brief Splits an axis-aligned rounded stock at an interior coordinate.
 * @param stock Verified box with one quarter-cylinder edge.
 * @param axis Cartesian normal index.
 * @param position Coordinate of the cutting plane.
 * @param positive Whether the normal points towards increasing coordinates.
 * @return One solid per side, in negative then positive half-space order.
 */
[[nodiscard]] std::optional<BodyParts>
SplitRoundedStock(const RoundedStock& stock, int axis, double position, bool positive);

/**
 * @brief Cuts a quarter roll between its end caps or along its generators.
 * @param stock Verified rounded stock.
 * @param plane Oriented cutting plane.
 * @return Both closed sides, absent on unsupported intersections.
 */
[[nodiscard]] std::optional<BodyParts> SplitObliqueRoll(
    const RoundedStock& stock,
    const PlaneForm&    plane);

}

#endif
