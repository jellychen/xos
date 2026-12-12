/**
 * @file
 * @brief Delegates simple slicing requests to the validated pipeline.
 */

#include "slicer.h"

#include <sstream>

namespace XOS::PrinterSlicer {

/**
 * @brief Applies presets before slicing and forwards cooperative cancellation.
 * @param pipeline Fresh pipeline with no borrowed profile state.
 * @return Configuration status.
 */
SliceError Slicer::Configure(Pipeline& pipeline) const noexcept {
    pipeline.stop_ = stop_;
    if (supports_) {
        pipeline.UseAutomaticSupports();
    }
    return pipeline.SetPrinterProfile(printer_);
}

/**
 * @brief Retains all geometry and the resolved printer from one pipeline run.
 * @param mesh Input geometry borrowed for the call.
 * @return Owned model or the first failure.
 */
std::variant<SlicedModel, SliceError> Slicer::Slice(const MeshView& mesh) const noexcept {
    Pipeline pipeline;
    if (auto error = Configure(pipeline)) {
        return error;
    }
    return SliceModel(mesh, pipeline);
}

/**
 * @brief Streams a validated job without retaining the original geometry.
 * @param mesh Input geometry borrowed for the call.
 * @param output Destination stream.
 * @return Status of configuration, slicing or export.
 */
SliceError Slicer::Gcode(const MeshView& mesh, std::ostream& output) const noexcept {
    Pipeline pipeline;
    if (auto error = Configure(pipeline)) {
        return error;
    }
    return SliceToGcode(mesh, output, pipeline);
}

/**
 * @brief Moves the completed stream buffer into the result without publishing partial data.
 * @param mesh Input geometry borrowed for the call.
 * @return Complete file or structured failure.
 */
std::variant<std::string, SliceError> Slicer::Gcode(const MeshView& mesh) const noexcept {
#if defined(PRINTER_SLICER_UNSUPPORTED)
    static_cast<void>(mesh);
    return SliceError{ErrorCode::UNSUPPORTED, "unsupported"};
#else
    try {
        std::ostringstream output;
        if (auto error = Gcode(mesh, output)) {
            return error;
        }
        return std::move(output).str();
    } catch (const std::bad_alloc&) {
        return SliceError{ErrorCode::RESOURCE_LIMIT, "Insufficient memory for G-code."};
    } catch (...) {
        return SliceError{ErrorCode::IO_ERROR, "Unable to collect G-code."};
    }
#endif
}

}
