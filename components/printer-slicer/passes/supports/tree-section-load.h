/**
 * @file
 * @brief Provides the circular tube sizing model used by calibrated tree supports.
 */

#ifndef PRINTER_SLICER_PASSES_SUPPORTS_TREE_SECTION_LOAD_H
#define PRINTER_SLICER_PASSES_SUPPORTS_TREE_SECTION_LOAD_H

#include "../../tree-support-mechanics.h"

#include <cstddef>
#include <optional>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Tests the combined stress and buckling constraints of a hollow circular section.
 * @param mechanics Calibrated material and load assumptions.
 * @param width Deposited shell thickness in millimeters.
 * @param radius Tube outer radius in millimeters.
 * @param height Unbraced height above this section in millimeters.
 * @param eccentricity Conservative axial load offset in millimeters.
 * @param tips Number of supported contact points routed through this section.
 * @return True when the section passes both modeled constraints.
 */
[[nodiscard]] bool SupportsTreeLoad(
    const TreeSupportMechanics& mechanics,
    double                      width,
    double                      radius,
    double                      height,
    double                      eccentricity,
    std::size_t                 tips) noexcept;

/**
 * @brief Finds the smallest printable tube radius meeting the modeled constraints.
 * @param mechanics Calibrated material and load assumptions.
 * @param width Deposited shell thickness in millimeters.
 * @param height Unbraced height above this section in millimeters.
 * @param eccentricity Conservative axial load offset in millimeters.
 * @param tips Number of supported contact points routed through this section.
 * @return Required outer radius, or no value if the configured limit cannot carry the load.
 */
[[nodiscard]] std::optional<double> RequiredTreeRadius(
    const TreeSupportMechanics& mechanics,
    double                      width,
    double                      height,
    double                      eccentricity,
    std::size_t                 tips) noexcept;

}

#endif
