/**
 * @file fit.h
 * @brief Matches cylindrical faces to catalogue sizes.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_THREADS_FIT_H
#define TS_SOLID_THREADS_FIT_H

#include "specification.h"

namespace XOS::TS::Solid::Threads {

/**
 * @brief Selection policy for a drilled hole.
 */
enum class FitRule : std::uint8_t {
    /**
     * @brief Prefer a matching basic major diameter.
     */
    NOMINAL,
    /**
     * @brief Choose the closest default tap drill.
     */
    DRILL_ONLY
};

/**
 * @brief Selects the first nearest admissible thread, including larger family sizes.
 * @param item Preferred series.
 * @param diameter Diameter of the model face in millimetres.
 * @param side Shaft or bore.
 * @param rule How to interpret a bore diameter.
 * @return Canonical designation or no fit beyond the radial envelope.
 */
[[nodiscard]] std::optional<std::string>
Fit(Item item, double diameter, Side side, FitRule rule = FitRule::NOMINAL);

/**
 * @brief Tests direct pitch clearance and the nominal size fallback.
 * @param thread Resolved thread.
 * @param side Shaft or bore.
 * @param diameter Diameter of the model face in millimetres.
 * @return True for a compatible diameter.
 */
[[nodiscard]] bool Fits(const Specification& thread, Side side, double diameter);

}

#endif
