/**
 * @file
 * @brief Extracts support stroke geometry from a single deposition layer.
 */

#ifndef PRINTER_SLICER_PREVIEW_SUPPORT_STROKES_H
#define PRINTER_SLICER_PREVIEW_SUPPORT_STROKES_H

#include "../preview-mesh.h"

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Appends capped solids for the depositing support segments on one layer.
 * @param layer Source paths and deposition interval.
 * @param options Output budget and cancellation.
 * @param mesh Indexed output.
 * @return NONE or a structured geometry, budget or cancellation failure.
 */
[[nodiscard]] SliceError
AppendSupportStrokes(const Layer& layer, const PreviewOptions& options, PreviewMesh& mesh);

}

#endif
