/**
 * @file
 * @brief Connects the actual export machine to the support planning stage.
 */

#ifndef PRINTER_SLICER_FORMATS_SLICE_FOR_GCODE_H
#define PRINTER_SLICER_FORMATS_SLICE_FOR_GCODE_H

#include "../printer-slicer.h"

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Slices on the configured pipeline using the final export profile for support timing.
 * @param mesh Input triangles.
 * @param pipeline Process options, motion model and interceptors.
 * @param options Selected export machine.
 * @return Complete layers or a slicing error.
 */
[[nodiscard]] SliceResult
SliceForGcode(const MeshView& mesh, const Pipeline& pipeline, const GcodeOptions& options) noexcept;

}

#endif
