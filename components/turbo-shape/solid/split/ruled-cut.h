/**
 * @file ruled-cut.h
 * @brief Splits a ruled stock between planar caps without relying on construction history.
 */

#ifndef TS_SOLID_SPLIT_RULED_CUT_H
#define TS_SOLID_SPLIT_RULED_CUT_H

#include "body-parts.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Cuts all generators of a prism with one rational ruled wall.
 * @param shell Input topology with complete patch geometry.
 * @param plane Oriented section separating the caps.
 * @return Closed negative and positive parts, absent on ambiguous topology.
 */
[[nodiscard]] std::optional<BodyParts> SplitRuled(const Boundary& shell, const PlaneForm& plane);

}

#endif
