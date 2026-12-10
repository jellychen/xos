/**
 * @file
 * @brief Formats checked paths as Cartesian G-code with relative filament motion.
 */

#include "../gcode.h"

#include "../geometry/path-widths.h"
#include "../geometry/ring-index.h"
#include "plan-gcode-paths.h"
#include "support-contact-check.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <numbers>
#include <optional>
#include <string>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vector_relational.hpp>

namespace XOS::PrinterSlicer {

namespace {

/**
 * @brief Shorter moves are merged into the next printable move during export, in millimeters.
 */
constexpr double kMinExtrusionMove = 1e-5;

/**
 * @brief Checks settings against finite positive process and serialization limits.
 * @param options Machine and process values.
 * @return True when the requested profile is representable.
 */
bool ValidProfile(const GcodeOptions& options) {
    const auto& size = options.build_size_;
    return glm::all(glm::greaterThan(size, glm::dvec3(0.0))) &&
           glm::all(glm::lessThanEqual(size, glm::dvec3(1e6))) &&
           std::isfinite(options.xy_shift_.x) && std::isfinite(options.xy_shift_.y) &&
           options.filament_diameter_ >= 0.5 && options.filament_diameter_ <= 4.0 &&
           options.max_flow_ >= 0.01 && options.max_flow_ <= 1000.0 &&
           options.travel_speed_ >= 0.01 && options.travel_speed_ <= 1000.0 &&
           options.print_speed_ >= 0.01 && options.print_speed_ <= 1000.0 &&
           options.outer_speed_ >= 0.01 && options.outer_speed_ <= 1000.0 &&
           options.bridge_speed_ >= 0.01 && options.bridge_speed_ <= 1000.0 &&
           options.bridge_flow_ >= 0.1 && options.bridge_flow_ <= 2.0 &&
           options.retraction_ >= 0.0 && options.retraction_ <= 20.0 &&
           options.retract_speed_ >= 0.01 && options.retract_speed_ <= 200.0 &&
           options.nozzle_temperature_ > 0 && options.nozzle_temperature_ <= 500 &&
           options.bed_temperature_ <= 150;
}

/**
 * @brief Verifies that every deposited bead can be placed on the requested machine.
 * @param layers Sliced deposition intervals and paths.
 * @param options Machine layout and placement settings.
 * @param shift Receives the translation to use when exporting.
 * @return Failure or NONE before writing to the stream.
 */
SliceError Place(std::span<const Layer> layers, const GcodeOptions& options, glm::dvec2& shift) {
    glm::dvec2 low(std::numeric_limits<double>::infinity());
    glm::dvec2 high(-std::numeric_limits<double>::infinity());
    double     previous = 0.0;
    // An internal gap needs matching roof contacts on the last depositing layer.
    std::size_t firstEmpty = layers.size();
    for (std::size_t i = 0; i < layers.size(); ++i) {
        const auto&  layer  = layers[i];
        const double height = layer.top_z_ - layer.bottom_z_;
        if (layer.bottom_z_ != previous || !(height >= kMinExtrusionMove) ||
            layer.top_z_ > options.build_size_.z) {
            return {ErrorCode::INVALID_TOOLPATH, "Layer elevations exceed the machine profile.", i};
        }
        if (layer.has_unresolved_walls_) {
            return {ErrorCode::INCOMPLETE_TOOLPATH, "Layer has unresolved wall geometry.", i};
        }
        // Use the contour hierarchy whenever another island or a hole could mask missing extrusion.
        std::optional<Detail::RingIndex> rings;
        std::vector<bool>                covered;
        auto                             missing = std::size_t{0};
        if (layer.contours_.size() > 1) {
            rings.emplace(layer.contours_);
            missing = static_cast<std::size_t>(
                std::count_if(layer.contours_.begin(), layer.contours_.end(), [](const auto& ring) {
                    return !ring.hole_;
                }));
            if (!rings->IsValid() || missing == 0) {
                return {ErrorCode::INVALID_CONTOUR, "Invalid model island geometry.", i};
            }
            covered.resize(layer.contours_.size(), false);
        }
        bool hasModelExtrusion = false;
        for (const auto& path : layer.paths_) {
            if (path.points_.size() < (path.closed_ ? 3u : 2u) ||
                !Detail::HasValidWidths(path, height) || path.role_ < PathRole::OUTER_WALL ||
                path.role_ > PathRole::SUPPORT_INTERFACE) {
                return {ErrorCode::INVALID_TOOLPATH, "Invalid G-code path geometry.", i};
            }
            // A stroke must travel far enough from its first point for the writer to emit it.
            const bool isModel =
                path.role_ != PathRole::SUPPORT && path.role_ != PathRole::SUPPORT_INTERFACE;
            bool hasMotion = false;
            for (std::size_t j = 0; j < path.points_.size(); ++j) {
                const auto point  = path.points_[j];
                const auto radius = glm::dvec2(Detail::WidthAtPoint(path, j) * 0.5);
                if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
                    return {ErrorCode::INVALID_TOOLPATH, "Nonfinite extrusion point.", i};
                }
                low  = glm::min(low, point - radius);
                high = glm::max(high, point + radius);
                if (!hasMotion && glm::length(point - path.points_.front()) >= kMinExtrusionMove) {
                    hasMotion = true;
                    if (isModel && missing > 0) {
                        const auto sample =
                            path.points_.front() + (point - path.points_.front()) * 0.5;
                        const auto island = rings->FindIsland(sample);
                        if (island != Detail::kNoContour && !covered[island]) {
                            covered[island] = true;
                            --missing;
                        }
                    }
                }
            }
            if (!hasMotion) {
                return {ErrorCode::INCOMPLETE_TOOLPATH, "Path produces no depositing motion.", i};
            }
            hasModelExtrusion |= isModel;
        }
        if (!layer.contours_.empty() && !hasModelExtrusion) {
            return {ErrorCode::INCOMPLETE_TOOLPATH, "Model layer has no printable model paths.", i};
        }
        if (missing > 0) {
            return {ErrorCode::INCOMPLETE_TOOLPATH, "A model island has no printable paths.", i};
        }
        if (layer.paths_.empty()) {
            firstEmpty = std::min(firstEmpty, i);
        } else if (firstEmpty != layers.size() || !layer.support_contacts_.empty()) {
            if (!Detail::CheckSupportContacts(layers, i, firstEmpty, rings ? &*rings : nullptr)) {
                return {
                    ErrorCode::INCOMPLETE_TOOLPATH,
                    "Missing support contact or unexplained deposition gap.",
                    firstEmpty == layers.size() ? i : firstEmpty};
            }
            firstEmpty = layers.size();
        }
        previous = layer.top_z_;
    }
    if (!std::isfinite(low.x)) {
        return {ErrorCode::INVALID_TOOLPATH, "No extrusion paths to export."};
    }
    const auto bed = glm::dvec2(options.build_size_);
    shift          = options.xy_shift_;
    if (options.center_on_bed_) {
        shift += (bed - low - high) * 0.5;
    }
    if (!glm::all(glm::greaterThanEqual(low + shift, glm::dvec2(-1e-8))) ||
        !glm::all(glm::lessThanEqual(high + shift, bed + glm::dvec2(1e-8)))) {
        return {
            ErrorCode::INVALID_OPTIONS, "Extrusions do not fit inside the configured build area."};
    }
    return {};
}

/**
 * @brief Preflights all export requirements and resolves the translation on the build plate.
 * @param layers Finished deposition plan.
 * @param options Cartesian profile used for this export.
 * @param shift Receives the final XY translation.
 * @return Failure or NONE without emitting machine commands.
 */
SliceError
Prepare(std::span<const Layer> layers, const GcodeOptions& options, glm::dvec2& shift) noexcept {
    if (!ValidProfile(options)) {
        return {ErrorCode::INVALID_OPTIONS, "Invalid G-code machine profile."};
    }
    try {
        return Place(layers, options, shift);
    } catch (const std::bad_alloc&) {
        return {ErrorCode::RESOURCE_LIMIT, "Unable to allocate G-code preflight data."};
    } catch (const std::length_error&) {
        return {ErrorCode::RESOURCE_LIMIT, "G-code preflight exceeds container capacity."};
    } catch (...) {
        return {ErrorCode::INTERNAL_ERROR, "Unable to preflight G-code paths."};
    }
}

/**
 * @brief Appends a locale-independent fixed decimal number to the output buffer.
 * @param buffer Pending G-code bytes.
 * @param value Finite value within the checked machine bounds.
 * @param precision Number of decimal places to retain.
 */
void Append(std::string& buffer, double value, int precision) {
    char       number[64];
    const auto result =
        std::to_chars(number, number + sizeof(number), value, std::chars_format::fixed, precision);
    if (result.ec != std::errc{}) {
        throw std::range_error("G-code value is out of range");
    }
    buffer.append(number, result.ptr);
}

/**
 * @brief Emits one XY move, with optional relative extrusion.
 * @param buffer G-code output buffer.
 * @param point Target in machine XY millimeters.
 * @param speed Feed rate in millimeters per second.
 * @param filament Filament length in millimeters, or zero for a travel.
 */
void AppendMove(std::string& buffer, glm::dvec2 point, double speed, double filament) {
    buffer += filament > 0.0 ? "G1 X" : "G0 X";
    Append(buffer, std::max(0.0, point.x), 5);
    buffer += " Y";
    Append(buffer, std::max(0.0, point.y), 5);
    if (filament > 0.0) {
        buffer += " E";
        Append(buffer, filament, 7);
    }
    buffer += " F";
    Append(buffer, speed * 60.0, 1);
    buffer += '\n';
}

/**
 * @brief Emits a standalone retraction or prime move.
 * @param buffer G-code output buffer.
 * @param amount Positive or negative filament length in millimeters.
 * @param options Machine retract feed rate.
 */
void AppendRetract(std::string& buffer, double amount, const GcodeOptions& options) {
    buffer += "G1 E";
    Append(buffer, amount, 5);
    buffer += " F";
    Append(buffer, options.retract_speed_ * 60.0, 1);
    buffer += '\n';
}

}

/**
 * @brief Runs the same structural and machine-envelope checks used before exporting G-code.
 * @param layers Finished deposition plan.
 * @param options Profile used to place and export the model.
 * @return Failure or NONE without emitting machine commands.
 */
SliceError ValidateGcodePlan(std::span<const Layer> layers, const GcodeOptions& options) noexcept {
    glm::dvec2 shift(0.0);
    return Prepare(layers, options, shift);
}

/**
 * @brief Validates the whole job before streaming formatted motion.
 * @param output Caller-owned stream.
 * @param layers Paths generated by a completed slice.
 * @param options Machine settings.
 * @return Failure or NONE.
 */
SliceError WriteGcode(
    std::ostream&          output,
    std::span<const Layer> layers,
    const GcodeOptions&    options) noexcept {
    try {
        glm::dvec2 shift(0.0);
        const auto placement = Prepare(layers, options, shift);
        if (placement.code_ != ErrorCode::NONE) {
            return placement;
        }

        // Absolute millimeter coordinates and relative filament mode are set explicitly.
        std::string buffer = "; XOS Printer Slicer\nG21\nG90\nM83\nM140 S";
        buffer.reserve(32768);
        buffer += std::to_string(options.bed_temperature_);
        buffer += "\nM104 S" + std::to_string(options.nozzle_temperature_) + "\nG28\n";
        if (options.bed_temperature_ != 0) {
            buffer += "M190 S" + std::to_string(options.bed_temperature_) + "\n";
        }
        buffer += "M109 S" + std::to_string(options.nozzle_temperature_) + "\nM83\n";

        const double filamentArea =
            std::numbers::pi * options.filament_diameter_ * options.filament_diameter_ * 0.25;
        glm::dvec2 position(0.0);
        bool       printed = false;
        for (std::size_t i = 0; i < layers.size(); ++i) {
            const auto& layer = layers[i];
            if (layer.paths_.empty()) {
                continue;
            }
            buffer += "; LAYER " + std::to_string(i) + "\nG0 Z";
            Append(buffer, layer.top_z_, 5);
            buffer += " F";
            Append(buffer, std::min(options.travel_speed_, 15.0) * 60.0, 1);
            buffer += '\n';

            const double height = layer.top_z_ - layer.bottom_z_;
            const auto   order  = Detail::PlanGcodePaths(layer, position - shift, printed, options);
            bool         previousSparse = false;
            for (const auto& [entry, reverse] : order) {
                const auto& path   = *entry;
                const auto  first  = (reverse ? path.points_.back() : path.points_.front()) + shift;
                const bool  sparse = path.role_ == PathRole::SPARSE_FILL;
                const bool  retract = Detail::NeedsGcodeRetraction(
                    layer,
                    position - shift,
                    first - shift,
                    printed,
                    previousSparse && sparse,
                    path.width_,
                    options);
                previousSparse = sparse;
                if (retract) {
                    AppendRetract(buffer, -options.retraction_, options);
                }
                AppendMove(buffer, first, options.travel_speed_, 0);
                if (retract) {
                    AppendRetract(buffer, options.retraction_, options);
                }
                position = first;

                const bool   bridge = path.role_ == PathRole::BRIDGE;
                const double requested =
                    bridge ? options.bridge_speed_
                           : (i == 0 || path.role_ == PathRole::OUTER_WALL ? options.outer_speed_
                                                                           : options.print_speed_);
                const double flow             = bridge ? options.bridge_flow_ : 1.0;
                const double heightCorrection = height * (1.0 - std::numbers::pi / 4.0);
                const double scale            = height * flow;
                const double uniformArea      = scale * (path.width_ - heightCorrection);
                const double uniformSpeed = std::min(requested, options.max_flow_ / uniformArea);
                for (std::size_t segment = 0; segment < path.SegmentCount(); ++segment) {
                    const auto   point    = reverse ? 0u : (segment + 1) % path.points_.size();
                    const auto   end      = path.points_[point] + shift;
                    const double distance = glm::length(end - position);
                    if (distance >= kMinExtrusionMove) {
                        double area  = uniformArea;
                        double speed = uniformSpeed;
                        if (!path.segment_widths_.empty()) {
                            area  = scale * (path.SegmentWidth(segment) - heightCorrection);
                            speed = std::min(requested, options.max_flow_ / area);
                        }
                        AppendMove(buffer, end, speed, distance * area / filamentArea);
                        printed  = true;
                        position = end;
                    }
                    if (buffer.size() >= 32768) {
                        if (!output.write(
                                buffer.data(), static_cast<std::streamsize>(buffer.size()))) {
                            return {ErrorCode::IO_ERROR, "Failed writing G-code stream.", i};
                        }
                        buffer.clear();
                    }
                }
            }
        }
        buffer += "M107\nM104 S0\nM140 S0\n";
        if (!output.write(buffer.data(), static_cast<std::streamsize>(buffer.size()))) {
            return {ErrorCode::IO_ERROR, "Failed finishing G-code stream."};
        }
        return {};
    } catch (const std::bad_alloc&) {
        return {ErrorCode::RESOURCE_LIMIT, "Unable to allocate G-code output buffer."};
    } catch (...) {
        return {ErrorCode::IO_ERROR, "Unable to write G-code."};
    }
}

/**
 * @brief Slices the input and exports machine motion only if both stages succeed.
 * @param mesh Input triangle geometry.
 * @param output Caller-owned stream.
 * @param pipeline Configurable slicing pipeline.
 * @param options G-code machine settings.
 * @return Failure or NONE.
 */
SliceError SliceToGcode(
    const MeshView&     mesh,
    std::ostream&       output,
    const Pipeline&     pipeline,
    const GcodeOptions& options) noexcept {
    auto result = Slice(mesh, pipeline);
    if (const auto* error = std::get_if<SliceError>(&result)) {
        return *error;
    }
    return WriteGcode(output, std::get<std::vector<Layer>>(result), options);
}

/**
 * @brief Adapts positioned triangles to the shared G-code entry point.
 * @param triangles Borrowed triangle array.
 * @param output Caller-owned stream.
 * @param pipeline Configurable slicing pipeline.
 * @param options G-code machine settings.
 * @return Failure or NONE.
 */
SliceError SliceToGcode(
    std::span<const Triangle> triangles,
    std::ostream&             output,
    const Pipeline&           pipeline,
    const GcodeOptions&       options) noexcept {
    return SliceToGcode(MeshView{.faces_ = triangles}, output, pipeline, options);
}

}
