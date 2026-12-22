/**
 * @file envelope.h
 * @brief Checks a two-way geometric edit budget on the actual output precision.
 */

#ifndef TS_SOUP_DOCTOR_ENVELOPE_H
#define TS_SOUP_DOCTOR_ENVELOPE_H

#include "soup/soup.h"

namespace XOS::TS::SoupDoctor::Detail {

/**
 * @brief Bounds continuous triangle interiors in both surface directions by adaptive subdivision.
 * @param source Original polygon soup.
 * @param target Edited polygon soup.
 * @param limit Maximum allowed model-space distance.
 * @return False on incomplete decomposition, excess deviation or unresolved subregions.
 */
[[nodiscard]] bool WithinEnvelope(const Soup& source, const Soup& target, double limit);

}

#endif
