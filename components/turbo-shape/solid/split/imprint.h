/**
 * @file imprint.h
 * @brief Shares the planar imprint implementation with history-aware splitting.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SPLIT_IMPRINT_H
#define TS_SOLID_SPLIT_IMPRINT_H

#include "plane-cut.h"
#include "split-record.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Applies all cuts to a private snapshot, with optional ancestry tracking.
 * @param body Source shell.
 * @param faces Selected original faces.
 * @param tools Ordered planes.
 * @param record Private output buffer or null to skip ancestry work.
 * @return Unpublished candidate on success.
 */
[[nodiscard]] std::optional<FaceParts> Imprint(
    const Body&                  body,
    std::span<const std::size_t> faces,
    std::span<const PlaneForm>   tools,
    SplitRecord*                 record);

/**
 * @brief Replaces the current history with its composition through one accepted cut.
 * @param record Private operation history.
 * @param before Current shell.
 * @param after Rebuilt shell with all input vertices retained.
 * @param offsets Prefix positions of descendant faces.
 * @param cut Shared edge crossing numbers.
 * @return False for incomplete or inconsistent ancestry.
 */
[[nodiscard]] bool TraceImprint(
    SplitRecord&                 record,
    const Boundary&              before,
    const Boundary&              after,
    std::span<const std::size_t> offsets,
    const PlaneCut&              cut);

}

#endif
