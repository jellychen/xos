/**
 * @file
 * @brief Measures structural and interface support material from deposited strokes.
 */

#include "../support-material.h"

#include "../geometry/extrusion-segments.h"
#include "../geometry/path-widths.h"

#include <algorithm>
#include <cmath>

namespace XOS::PrinterSlicer {

/**
 * @brief Accumulates both support roles with the same stroke length and bead model as export.
 * @param layers Sliced geometry and generated extrusion.
 * @param filamentDiameter Feedstock diameter in millimeters.
 * @return Support volume and filament length, or the first invalid support path.
 */
std::variant<SupportMaterial, SliceError> MeasureSupportMaterial(
    std::span<const Layer> layers,
    double                 filamentDiameter) noexcept {
    if (!(filamentDiameter >= 0.5 && filamentDiameter <= 4.0)) {
        return SliceError{ErrorCode::INVALID_OPTIONS, "Invalid support filament diameter."};
    }
    double volume = 0.0;
    for (std::size_t i = 0; i < layers.size(); ++i) {
        const auto&  layer  = layers[i];
        const double height = layer.top_z_ - layer.bottom_z_;
        for (const auto& path : layer.paths_) {
            if (!IsSupport(path.role_)) {
                continue;
            }
            if (!(height >= Detail::kMinExtrusionMove) ||
                path.points_.size() < (path.closed_ ? 3u : 2u) ||
                !Detail::HasValidWidths(path, height) ||
                !std::ranges::all_of(path.points_, [](glm::dvec2 point) {
                    return std::isfinite(point.x) && std::isfinite(point.y);
                })) {
                return SliceError{
                    ErrorCode::INVALID_TOOLPATH, "Invalid support extrusion geometry.", i};
            }
            bool deposits = false;
            Detail::VisitExtrusionSegments(
                path, false, [&](auto, auto, double length, double width) {
                    volume += length * Detail::BeadArea(height, width);
                    deposits = true;
                    return std::isfinite(volume);
                });
            if (!deposits || !std::isfinite(volume)) {
                return SliceError{
                    ErrorCode::INVALID_TOOLPATH, "Invalid support extrusion motion.", i};
            }
        }
    }
    const double filament = volume / Detail::FilamentArea(filamentDiameter);
    if (!std::isfinite(filament)) {
        return SliceError{ErrorCode::INVALID_TOOLPATH, "Support filament length is out of range."};
    }
    return SupportMaterial{volume, filament};
}

}
