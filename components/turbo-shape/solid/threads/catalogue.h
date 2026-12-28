/**
 * @file catalogue.h
 * @brief Shares immutable catalogue access with thread geometry.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_THREADS_CATALOGUE_H
#define TS_SOLID_THREADS_CATALOGUE_H

#include "series.h"

#include <array>

namespace XOS::TS::Solid::Threads::Detail {

/**
 * @brief Looks up a canonical label using ASCII case folding.
 * @param name Trimmed designation.
 * @param item Receives the owning series on success.
 * @return Borrowed size or null.
 */
[[nodiscard]] const Size* Lookup(std::string_view name, Item& item) noexcept;

/**
 * @brief Reads the additional standard dimensions of one nominal row.
 * @param size Listed row.
 * @return Native supplemental dimensions, zero for absent columns.
 */
[[nodiscard]] std::array<double, 5> Extra(const Size& size) noexcept;

}

#endif
