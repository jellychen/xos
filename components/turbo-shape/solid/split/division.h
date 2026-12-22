/**
 * @file division.h
 * @brief Propagates face and edge ids through capping and component compaction.
 * @details Adapted from SolidCore split and history operations. See solid/NOTICE.
 */

#ifndef TS_SOLID_SPLIT_DIVISION_H
#define TS_SOLID_SPLIT_DIVISION_H

#include "body-division.h"
#include "body-parts.h"
#include "plane-cut.h"
#include "solid/construct/section.h"
#include "solid/topo/component-map.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Stores parent numbers in emission order before component compaction.
 */
struct DivisionMap {
    /**
     * @brief Source numbers up to the first cap. Caps are appended after all inherited faces.
     */
    std::vector<std::size_t> parents_;

    /**
     * @brief Compacted shell indices in output order.
     */
    std::vector<ComponentMap> components_;
};

/**
 * @brief Executes one planar cut with optional topology recording.
 * @param body Immutable operand.
 * @param tool Oriented support.
 * @param sheet Optional bounded trim.
 * @param record Optional unpublished operation record.
 * @return Closed components or no result. With recording a valid miss returns an empty pair.
 */
[[nodiscard]] std::optional<BodyParts>
Divide(const Body& body, const PlaneForm& tool, const Section* sheet, BodyDivision* record);

/**
 * @brief Transfers face and edge tags through the component maps of both halves.
 * @param record Retained source and pending results.
 * @param parts Back and front components.
 * @param cut Plane intersection vertices.
 * @param back Back face numbers and local index maps.
 * @param front Front face numbers and local index maps.
 * @return True if every fragment can be attributed and both sides have sections.
 */
[[nodiscard]] bool TraceDivision(
    BodyDivision&      record,
    const BodyParts&   parts,
    const PlaneCut&    cut,
    const DivisionMap& back,
    const DivisionMap& front);

/**
 * @brief Publishes a single unchanged operand with identity numbering.
 * @param record Private operation record containing the source.
 */
void KeepWhole(BodyDivision& record);

/**
 * @brief Records the two cap and wall charts of axial solids.
 * @param record Private operation record.
 * @param parts Result of a valid axial cut.
 * @param tool Original plane.
 * @return True if both pieces have the original chart topology.
 */
[[nodiscard]] bool TraceRound(BodyDivision& record, const BodyParts& parts, const PlaneForm& tool);

}

#endif
