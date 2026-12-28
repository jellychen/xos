/**
 * @file roll-trace.h
 * @brief Traces the shared edge of two perpendicular fillets on a rectangular block.
 */

#ifndef TS_SOLID_BLEND_ROLL_TRACE_H
#define TS_SOLID_BLEND_ROLL_TRACE_H

#include "fillet-mitre.h"
#include "fillet-roll.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Marches the intersection from the side generator to the common tangent plane.
 * @param joint Exact endpoints shared with both incident faces.
 * @param large Larger fillet in the original stock coordinates.
 * @param small Smaller fillet in the same frame.
 * @return Clamped cubic trim or no value on cancellation, invalid input or failed convergence.
 */
[[nodiscard]] std::optional<Curve>
TraceRolls(const FilletMitre& joint, const FilletRoll& large, const FilletRoll& small);

}

#endif
