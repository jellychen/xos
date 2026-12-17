/**
 * @file
 * @brief Chooses deposition intervals and unambiguous section planes.
 */

#include "plan-layers.h"

#include "../../geometry/extrusion-segments.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Plans regular or cusp-limited layers over the mesh height.
 * @param mesh Indexed mesh in millimeters.
 * @param options Target thicknesses and output budget.
 * @param stop Cooperative cancellation.
 * @param layers Schedule destination.
 * @return Failure or NONE.
 * @throws std::bad_alloc If layer storage cannot be allocated.
 */
SliceError PlanLayers(
    const MeshIndex&    mesh,
    const SliceOptions& options,
    StopToken           stop,
    std::vector<Layer>& layers) {
    const double height = mesh.size_.z;
    double       bottom = 0.0;
    while (bottom < height) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while planning layers."};
        }
        if (layers.size() >= options.max_layers_) {
            return {ErrorCode::RESOURCE_LIMIT, "Layer limit exceeded."};
        }

        // A user-specified first layer takes precedence over adaptive slicing.
        const bool first = layers.empty() && options.first_layer_height_ > 0.0;
        double     step  = first ? options.first_layer_height_ : options.layer_height_;
        if (!first && options.cusp_tolerance_ > 0.0) {
            VisitFaces(mesh, bottom, bottom + step, [&](const IndexedFace& face) {
                // Recheck a facet's start after earlier candidates lowered this step.
                if (face.low_ < bottom + step && face.slope_ > 0.0) {
                    const double allowable = std::max(
                        options.minimum_layer_height_, options.cusp_tolerance_ / face.slope_);
                    step = std::min(step, std::max(allowable, face.low_ - bottom));
                }
            });
        }

        const double remaining = height - bottom;
        /*
         * A binary32 mesh can round an exact layer boundary slightly upwards.
         * Keep its actual top within half a G-code Z unit and the bead width.
         */
        if (IsRoundedLayerTop(height, bottom + step) &&
            (!options.generate_toolpaths_ || remaining <= options.line_width_)) {
            step = remaining;
        } else if (!first && remaining > step + 1e-11 && remaining < 1.5 * step) {
            step = remaining * 0.5;
        }
        const double target = bottom + step;
        const double top    = target >= height - 1e-11 ? height : target;
        Layer&       layer  = layers.emplace_back();
        layer.bottom_z_     = bottom;
        layer.top_z_        = top;
        layer.sample_z_     = std::midpoint(bottom, top);
        bottom              = top;
    }
    return {};
}

/**
 * @brief Validates the intervals and chooses a nearby nonvertex plane when needed.
 * @param mesh Vertical extent and sorted vertex elevations.
 * @param options Layer count and extrusion limits.
 * @param layers Layer schedule to validate.
 * @return Failure or NONE.
 */
SliceError
CheckSchedule(const MeshIndex& mesh, const SliceOptions& options, std::vector<Layer>& layers) {
    if (layers.size() > options.max_layers_) {
        return {ErrorCode::RESOURCE_LIMIT, "Layer limit exceeded."};
    }
    if (layers.empty() || layers.back().top_z_ != mesh.size_.z) {
        return {ErrorCode::INVALID_OPTIONS, "Layers must cover the full model height."};
    }

    double bottom = 0.0;
    for (std::size_t i = 0; i < layers.size(); ++i) {
        auto& layer = layers[i];
        if (layer.bottom_z_ != bottom || !(layer.top_z_ > bottom) ||
            !(layer.top_z_ <= mesh.size_.z) ||
            !(layer.sample_z_ > bottom && layer.sample_z_ < layer.top_z_) ||
            (options.generate_toolpaths_ && layer.top_z_ - bottom > options.line_width_ + 1e-10)) {
            return {ErrorCode::INVALID_OPTIONS, "Invalid deposition interval or sample plane.", i};
        }

        // Exact vertex hits are avoided so each intersection is keyed by a shared edge.
        auto level = std::lower_bound(mesh.levels_.begin(), mesh.levels_.end(), layer.sample_z_);
        if (level != mesh.levels_.end() && *level == layer.sample_z_) {
            const double high   = std::min(layer.top_z_, *std::next(level));
            const double low    = std::max(bottom, *std::prev(level));
            const double change = std::min(1e-7, (layer.top_z_ - bottom) * 0.01);
            if (high - layer.sample_z_ >= layer.sample_z_ - low) {
                layer.sample_z_ += std::min(change, (high - layer.sample_z_) * 0.5);
            } else {
                layer.sample_z_ -= std::min(change, (layer.sample_z_ - low) * 0.5);
            }
            if (layer.sample_z_ == *level) {
                return {
                    ErrorCode::INVALID_OPTIONS, "Layer has no usable nonvertex sample plane.", i};
            }
        }
        bottom = layer.top_z_;
    }
    return {};
}

}
