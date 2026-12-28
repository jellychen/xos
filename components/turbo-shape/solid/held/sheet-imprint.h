/**
 * @file sheet-imprint.h
 * @brief Keeps the shared intersection points of a bounded polygonal sheet cut.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_SHEET_IMPRINT_H
#define TS_SOLID_HELD_SHEET_IMPRINT_H

#include "solid/construct/planar-sheet.h"
#include "solid/topo/planar-face.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Connected regions of a single source face. No faces means the tool did not separate it.
 */
struct SheetImprint {
    /**
     * @brief Oriented rings reference one world position per intersection.
     */
    std::vector<glm::dvec3> points_;
    std::vector<PlanarFace> faces_;
};

/**
 * @brief Partitions the target only along complete common edges of the bounded faces.
 * @param body Single planar polygon with optional holes.
 * @param sheet Independent finite planar polygon.
 * @return Validated component boundaries, or no value for an unsafe or unsupported cut.
 */
[[nodiscard]] std::optional<SheetImprint> ImprintSheet(
    const PlanarSheet& body,
    const PlanarSheet& sheet);

}

#endif
