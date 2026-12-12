/**
 * @file
 * @brief Replays full and tapered support layouts on the same printer motion model.
 */

#include "support-taper.h"

#include "../../gcode.h"

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Compares a pair of complete plans with identical contacts and narrower eligible strokes.
 * @param layers Full-core job updated in place with the winning endpoints.
 * @param changes Alternate endpoints of the strictly shortened strokes.
 * @param timing Real export and acceleration settings.
 * @param stop Job cancellation token.
 * @return NONE or a structured failure.
 */
SliceError SelectSupportTaper(
    std::span<Layer>        layers,
    std::span<SupportTaper> changes,
    const SupportTiming&    timing,
    StopToken               stop) {
    if (changes.empty()) {
        return {};
    }
    const auto swapEndpoints = [&] {
        for (auto& change : changes) {
            auto& points = layers[change.layer_].paths_[change.path_].points_;
            std::swap(points.front(), change.a_);
            std::swap(points.back(), change.b_);
        }
    };
    const auto failure = [&](const std::variant<double, SliceError>& result) -> SliceError {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled during whole-job support timing."};
        }
        if (const auto* error = std::get_if<SliceError>(&result)) {
            switch (error->code_) {
            case ErrorCode::RESOURCE_LIMIT:
            case ErrorCode::INTERNAL_ERROR:
            case ErrorCode::IO_ERROR:
            case ErrorCode::CANCELLED:      return *error;
            default:                        break;
            }
        }
        return {};
    };
    const auto full = EstimatePrintTime(layers, timing.gcode_, timing.motion_, stop);
    if (const auto error = failure(full); error.code_ != ErrorCode::NONE) {
        return error;
    }
    swapEndpoints();
    const auto compact = EstimatePrintTime(layers, timing.gcode_, timing.motion_, stop);
    if (const auto error = failure(compact); error.code_ != ErrorCode::NONE) {
        swapEndpoints();
        return error;
    }
    const auto* fullSeconds    = std::get_if<double>(&full);
    const auto* compactSeconds = std::get_if<double>(&compact);

    // Standalone geometry jobs may fall outside the comparison printer's envelope.
    // Keep the full layout when the compact plan cannot be timed on that printer.
    if (!compactSeconds || (fullSeconds && *compactSeconds > *fullSeconds)) {
        swapEndpoints();
    }
    return {};
}

}
