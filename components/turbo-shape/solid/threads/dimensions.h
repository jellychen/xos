/**
 * @file dimensions.h
 * @brief Declares thread profile evaluation in catalogue units.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_THREADS_DIMENSIONS_H
#define TS_SOLID_THREADS_DIMENSIONS_H

#include "specification.h"

namespace XOS::TS::Solid::Threads::Detail {

/**
 * @brief Computes basic dimensions and the exact cutting section from a size row.
 * @param item Catalogue series.
 * @param row Native dimensions and supplementary standard data.
 * @param custom Custom profile, absent for a standard series.
 * @param angle Included angle of a custom V in degrees.
 * @param listed True for an original catalogue entry.
 * @return Specification in millimetres or no value for invalid geometry.
 */
[[nodiscard]] std::optional<Specification>
Resolve(Item item, const Size& row, std::optional<Custom> custom, double angle, bool listed);

}

#endif
