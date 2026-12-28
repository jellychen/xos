/**
 * @file inch.h
 * @brief Resolves standard inch spellings and special inch sizes.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_THREADS_INCH_H
#define TS_SOLID_THREADS_INCH_H

#include "specification.h"

namespace XOS::TS::Solid::Threads::Detail {

/**
 * @brief Reads a fractional or decimal inch callout with a series symbol.
 * @param text Lowercase callout without handedness or class.
 * @return Canonical specification or no matching size.
 */
[[nodiscard]] std::optional<Specification> InchCallout(std::string_view text);

/**
 * @brief Formats an unlisted inch size on the standard precision grid.
 * @param item Selected inch series.
 * @param major Major diameter in millimetres.
 * @param pitch Pitch in millimetres.
 * @return Standard label for a valid size.
 */
[[nodiscard]] std::optional<std::string> InchLabel(Item item, double major, double pitch);

}

#endif
