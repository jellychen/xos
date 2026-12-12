/**
 * @file
 * @brief Reuses a finished job for export and motion estimation.
 */

#include "sliced-model.h"

#include "gcode.h"

namespace XOS::PrinterSlicer {

/**
 * @brief Exports existing toolpaths with the original machine constraints.
 * @param output Borrowed output stream.
 * @return NONE or a structured preflight or write failure.
 */
SliceError SlicedModel::WriteGcode(std::ostream& output) const noexcept {
    return PrinterSlicer::WriteGcode(output, layers_, timing_.gcode_);
}

/**
 * @brief Replays the same stored machine commands used for export.
 * @return Estimated motion duration in seconds or a structured error.
 */
std::variant<double, SliceError> SlicedModel::EstimatePrintTime() const noexcept {
    return PrinterSlicer::EstimatePrintTime(layers_, timing_.gcode_, timing_.motion_);
}

}
