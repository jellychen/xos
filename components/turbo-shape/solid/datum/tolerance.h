/**
 * @file tolerance.h
 * @brief Selects the spatial coincidence tolerance from a model size.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_DATUM_TOLERANCE_H
#define TS_SOLID_DATUM_TOLERANCE_H

namespace XOS::TS::Solid {

/**
 * @brief Applies the ordered size bands of SmTol, including its default-size sentinel.
 * @param size Characteristic size in model units.
 * @return Zone distance in the same units.
 */
[[nodiscard]] double ZoneToleranceForSize(double size) noexcept;

}

#endif
