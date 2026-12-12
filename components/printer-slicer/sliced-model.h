/**
 * @file
 * @brief Exposes an owned slicing result with original, model and support geometry.
 */

#ifndef PRINTER_SLICER_SLICED_MODEL_H
#define PRINTER_SLICER_SLICED_MODEL_H

#include "layer-record.h"
#include "original-mesh.h"
#include "preview-mesh.h"
#include "support-material.h"
#include "support-timing.h"
#include "system-support.h"

namespace XOS::PrinterSlicer {

/**
 * @brief Owns the original triangles and ordered layers from a single pipeline run.
 */
struct SlicedModel {
    /**
     * @brief Indexed, input-coordinate source geometry.
     */
    OriginalMesh original_;
    /**
     * @brief Independent bed-relative slices in print order, usable with the G-code API.
     */
    std::vector<Layer> layers_;
    /**
     * @brief Snapshot of numeric printer and motion settings used when slicing.
     */
    SupportTiming timing_{};

    /**
     * @brief Writes these exact layers with the captured machine settings.
     * @param output Caller-owned output stream.
     * @return NONE on success or a structured preflight or stream error.
     */
    [[nodiscard]] SliceError WriteGcode(std::ostream& output) const noexcept;

    /**
     * @brief Estimates motion for these layers without reslicing the original mesh.
     * @return Estimated motion seconds or a structured error.
     */
    [[nodiscard]] std::variant<double, SliceError> EstimatePrintTime() const noexcept;

    /**
     * @brief Measures support extrusion with the selected filament diameter.
     * @return Support volume and filament length or an error.
     */
    [[nodiscard]] std::variant<SupportMaterial, SliceError> MeasureSupportMaterial()
        const noexcept {
        return PrinterSlicer::MeasureSupportMaterial(layers_, timing_.gcode_.filament_diameter_);
    }

    /**
     * @brief Extracts closed model sections as indexed triangles.
     * @param options Optional layer window, cancellation token and triangle budget.
     * @return Model-only triangulation or an error.
     */
    [[nodiscard]] PreviewResult ModelMesh(const PreviewOptions& options = {}) const noexcept {
        return BuildPreviewMesh(layers_, options);
    }

    /**
     * @brief Extracts the deposited support and interface strokes as indexed triangles.
     * @param options Optional layer window, cancellation token and triangle budget.
     * @return Support-only triangulation or an error.
     */
    [[nodiscard]] PreviewResult SupportMesh(const PreviewOptions& options = {}) const noexcept {
        return BuildSupportMesh(layers_, options);
    }

    /**
     * @brief Saves one complete layer or its model or support contribution to a binary stream.
     * @param output Destination stream.
     * @param index Zero-based layer index.
     * @param part Geometry selection.
     * @return NONE on success or a structured failure.
     */
    [[nodiscard]] SliceError WriteLayer(
        std::ostream& output,
        std::size_t   index,
        LayerPart     part = LayerPart::ALL) const noexcept {
        if (IsCurrentSystemSupported() == SystemSupport::UNSUPPORTED) {
            return {ErrorCode::UNSUPPORTED, "unsupported"};
        }
        if (index >= layers_.size()) {
            return {ErrorCode::INVALID_OPTIONS, "Layer index is outside the sliced model.", index};
        }
        return PrinterSlicer::WriteLayer(output, layers_[index], index, part);
    }
};

}

#endif
