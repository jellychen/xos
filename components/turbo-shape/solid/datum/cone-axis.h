/**
 * @file cone-axis.h
 * @brief Extracts the apex and semi-angle of a linear radius law.
 * @details Adapted from USD BRep SmCone. See solid/NOTICE.
 */

#ifndef TS_SOLID_DATUM_CONE_AXIS_H
#define TS_SOLID_DATUM_CONE_AXIS_H

#include "line.h"
#include "solid/surface/axial.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Resolves the oriented axis using the stored degree convention of SmCone.
 * @param wall Linear analytic support in increasing height order.
 * @return Apex line toward the wider end and positive half-angle in radians.
 */
[[nodiscard]] std::optional<std::pair<DatumLine, double>> ConeAxis(const AxialForm& wall) noexcept;

}

#endif
