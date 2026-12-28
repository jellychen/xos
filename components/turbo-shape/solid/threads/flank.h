/**
 * @file flank.h
 * @brief Provides thread angle evaluation independent of platform contraction.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_THREADS_FLANK_H
#define TS_SOLID_THREADS_FLANK_H

namespace XOS::TS::Solid::Threads::Detail {

/**
 * @brief Evaluates the tangent on the standard reduced flank interval.
 * @param radians Angle in radians.
 * @return Signed tangent.
 */
[[nodiscard]] double FlankTangent(double radians) noexcept;

}

#endif
