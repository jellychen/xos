/**
 * @file axial.h
 * @brief Declares exact axial feature operations on solids with planar seats.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_BOOLEAN_AXIAL_H
#define TS_SOLID_BOOLEAN_AXIAL_H

#include "boolean.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Intersects a full round tool with planar seats along its axis.
 * @param stock Immutable workpiece.
 * @param tool Full cylinder or linear taper.
 * @param wall Exact exterior support of the tool.
 * @param op Requested operation.
 * @param first True if the tool is the first operand.
 * @return All closed components or no value on unresolved or partial rim contact.
 */
[[nodiscard]] std::optional<std::vector<Body>>
AxialBoolean(const Body& stock, const Body& tool, const AxialForm& wall, BoolOp op, bool first);

}

#endif
