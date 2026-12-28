/**
 * @file step-contact.h
 * @brief Exchanges periodic edges with their two explicit surface parameter curves.
 * @details See solid/NOTICE for the cylinder contact conventions.
 */

#ifndef TS_SOLID_IO_STEP_CONTACT_H
#define TS_SOLID_IO_STEP_CONTACT_H

#include "step-space.h"
#include "solid/topo/boundary.h"

#include <unordered_set>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Converts one directed UV curve to increasing spatial-edge orientation.
 * @param shell Verified periodic shell.
 * @param use Directed edge use.
 * @return Parameter curve in STEP support units, or no result on failure.
 */
[[nodiscard]] std::optional<Curve> StepContact(const Boundary& shell, unsigned use);

/**
 * @brief Recognizes and verifies a cylinder with full spline rings and paired parameter seams.
 * @param model Parsed STEP records.
 * @param space Coordinate decoder for this shell.
 * @param ids Ordered face references in the closed shell.
 * @param used Shared topology identifiers already consumed by the document.
 * @param budget Remaining spline allocations in control points.
 * @param bodies Receives a complete shell only after validation.
 * @return Empty when the ordinary shell reader should handle this representation.
 */
[[nodiscard]] ReadStatus ReadStepContacts(
    const StepModel&              model,
    const StepSpace&              space,
    std::string_view              ids,
    std::unordered_set<unsigned>& used,
    std::size_t&                  budget,
    std::vector<Body>&            bodies);
}

#endif
