/**
 * @file
 * @brief Reports material required by the support paths of a finished slice.
 */

#ifndef PRINTER_SLICER_SUPPORT_MATERIAL_H
#define PRINTER_SLICER_SUPPORT_MATERIAL_H

#include "layer.h"
#include "slice-error.h"

#include <span>
#include <variant>

namespace XOS::PrinterSlicer {

/**
 * @brief Planned consumption for structural supports and their contact interfaces.
 */
struct SupportMaterial {
    /**
     * @brief Extruded material in cubic millimeters.
     */
    double volume_mm3_ = 0.0;
    /**
     * @brief Corresponding length of feedstock in millimeters.
     */
    double filament_mm_ = 0.0;
};

/**
 * @brief Measures generated support extrusion without slicing again or writing G-code.
 * @param layers Completed slice with toolpaths. Empty or support-free layers yield zero.
 * @param filamentDiameter Feedstock diameter in millimeters, in the range 0.5 to 4.
 * @return Support material or a structured error for invalid support paths or diameter.
 * @details Uses the writer's bead model before G-code decimal rounding. Retraction, priming,
 * and model extrusion are excluded. Machine fit is checked separately by ValidateGcodePlan.
 */
[[nodiscard]] std::variant<SupportMaterial, SliceError> MeasureSupportMaterial(
    std::span<const Layer> layers,
    double                 filamentDiameter = 1.75) noexcept;

}

#endif
