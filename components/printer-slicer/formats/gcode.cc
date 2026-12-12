/**
 * @file
 * @brief Formats checked paths as Cartesian G-code with relative filament motion.
 */

#include "../gcode.h"

#include "../geometry/path-widths.h"
#include "../geometry/segment-distance.h"
#include "../geometry/ring-index.h"
#include "../geometry/extrusion-segments.h"
#include "plan-gcode-paths.h"
#include "slice-for-gcode.h"
#include "motion-time.h"
#include "support-contact-check.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <optional>
#include <string>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vector_relational.hpp>

namespace XOS::PrinterSlicer {

/**
 * @brief Checks settings against finite positive process and serialization limits.
 * @return True when the requested profile is representable.
 */
bool GcodeOptions::IsValid() const noexcept {
    const auto& options = *this;
    const auto& size    = options.build_size_;
    return glm::all(glm::greaterThan(size, glm::dvec3(0.0))) &&
           glm::all(glm::lessThanEqual(size, glm::dvec3(1e6))) &&
           (options.bed_shape_ == BedShape::RECTANGULAR ||
            (options.bed_shape_ == BedShape::CIRCULAR && size.x == size.y)) &&
           options.z_speed_ >= 0.01 && options.z_speed_ <= 1000.0 &&
           std::isfinite(options.xy_shift_.x) && std::isfinite(options.xy_shift_.y) &&
           options.filament_diameter_ >= 0.5 && options.filament_diameter_ <= 4.0 &&
           options.max_flow_ >= 0.01 && options.max_flow_ <= 1000.0 &&
           options.travel_speed_ >= 0.01 && options.travel_speed_ <= 1000.0 &&
           options.print_speed_ >= 0.01 && options.print_speed_ <= 1000.0 &&
           options.outer_speed_ >= 0.01 && options.outer_speed_ <= 1000.0 &&
           options.top_speed_ >= 0.01 && options.top_speed_ <= 1000.0 && options.top_flow_ >= 0.1 &&
           options.top_flow_ <= 2.0 && options.ironing_speed_ >= 0.01 &&
           options.ironing_speed_ <= 1000.0 && options.ironing_flow_ >= 0.001 &&
           options.ironing_flow_ <= 1.0 && options.top_fan_percent_ >= -1 &&
           options.top_fan_percent_ <= 100 && options.bridge_speed_ >= 0.01 &&
           options.bridge_speed_ <= 1000.0 && options.bridge_flow_ >= 0.1 &&
           options.bridge_flow_ <= 2.0 && options.retraction_ >= 0.0 &&
           options.retraction_ <= 20.0 && options.retract_speed_ >= 0.01 &&
           options.retract_speed_ <= 200.0 && options.minimum_layer_seconds_ >= 0.0 &&
           options.minimum_layer_seconds_ <= 3600.0 && options.cooling_speed_floor_ratio_ >= 0.1 &&
           options.cooling_speed_floor_ratio_ <= 1.0 && options.nozzle_temperature_ > 0 &&
           options.nozzle_temperature_ <= 500 && options.bed_temperature_ <= 150 &&
           (options.has_heated_bed_ || options.bed_temperature_ == 0);
}

namespace {

/**
 * @brief Verifies that every deposited bead can be placed on the requested machine.
 * @param layers Sliced deposition intervals and paths.
 * @param options Machine layout and placement settings.
 * @param stop Optional replay cancellation token.
 * @param shift Receives the translation to use when exporting.
 * @return Failure or NONE before writing to the stream.
 */
SliceError Place(
    std::span<const Layer> layers,
    const GcodeOptions&    options,
    glm::dvec2&            shift,
    StopToken              stop) {
    glm::dvec2 low(std::numeric_limits<double>::infinity());
    glm::dvec2 high(-std::numeric_limits<double>::infinity());
    double     previous = 0.0;
    // An internal gap needs matching roof contacts on the last depositing layer.
    std::size_t firstEmpty = layers.size();
    for (std::size_t i = 0; i < layers.size(); ++i) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled during G-code preflight.", i};
        }
        const auto&  layer  = layers[i];
        const double height = layer.top_z_ - layer.bottom_z_;
        if (layer.bottom_z_ != previous || !(height >= Detail::kMinExtrusionMove) ||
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
        const bool checkCavity = !options.allow_enclosed_supports_ && rings &&
                                 std::ranges::any_of(layer.contours_, [](const Contour& ring) {
                                     return ring.sealed_void_;
                                 });
        std::vector<std::pair<std::size_t, Detail::Bounds>> cavities;
        if (checkCavity) {
            for (std::size_t j = 0; j < layer.contours_.size(); ++j) {
                const auto& ring = layer.contours_[j];
                if (!ring.sealed_void_) {
                    continue;
                }
                Detail::Bounds box{ring.points_.front(), ring.points_.front()};
                for (const auto point : ring.points_) {
                    box[0] = glm::min(box[0], point);
                    box[1] = glm::max(box[1], point);
                }
                cavities.emplace_back(j, box);
            }
        }
        bool hasModelExtrusion = false;
        for (const auto& path : layer.paths_) {
            if (path.points_.size() < (path.closed_ ? 3u : 2u) ||
                !Detail::HasValidWidths(path, height) || path.role_ < PathRole::OUTER_WALL ||
                path.role_ > PathRole::IRONING) {
                return {ErrorCode::INVALID_TOOLPATH, "Invalid G-code path geometry.", i};
            }
            // A stroke must travel far enough from its first point for the writer to emit it.
            const bool isModel   = !IsSupport(path.role_) && path.role_ != PathRole::IRONING;
            bool       hasMotion = false;
            for (std::size_t j = 0; j < path.points_.size(); ++j) {
                const auto point  = path.points_[j];
                const auto radius = glm::dvec2(Detail::WidthAtPoint(path, j) * 0.5);
                if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
                    return {ErrorCode::INVALID_TOOLPATH, "Nonfinite extrusion point.", i};
                }
                low  = glm::min(low, point - radius);
                high = glm::max(high, point + radius);
                if (!hasMotion &&
                    glm::length(point - path.points_.front()) >= Detail::kMinExtrusionMove) {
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
            if (IsSupport(path.role_) && checkCavity) {
                const bool clear = Detail::VisitExtrusionSegments(
                    path, false, [&](glm::dvec2 a, glm::dvec2 b, double, double width) {
                        const auto owner = rings->FindContaining(a);
                        if (owner != Detail::kNoContour && layer.contours_[owner].sealed_void_) {
                            return false;
                        }
                        const double radius = width * 0.5;
                        for (const auto& [id, box] : cavities) {
                            if (glm::any(glm::lessThan(glm::max(a, b) + radius, box[0])) ||
                                glm::any(glm::greaterThan(glm::min(a, b) - radius, box[1]))) {
                                continue;
                            }
                            const auto& vertices = layer.contours_[id].points_;
                            for (std::size_t j = 0; j < vertices.size(); ++j) {
                                if (Detail::SegmentDistanceSquared(
                                        a, b, vertices[j], vertices[(j + 1) % vertices.size()]) <
                                    radius * radius) {
                                    return false;
                                }
                            }
                        }
                        return true;
                    });
                if (!clear) {
                    return {
                        ErrorCode::ENCLOSED_SUPPORT,
                        "Support is trapped inside a sealed cavity.",
                        i};
                }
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
    /*
     * Place the complete bead envelope in machine coordinates. Center-origin
     * printers must retain negative coordinates through validation and formatting.
     */
    const auto bed    = glm::dvec2(options.build_size_);
    const auto center = options.center_origin_ ? glm::dvec2(0.0) : bed * 0.5;
    shift             = options.xy_shift_;
    if (options.center_on_bed_) {
        shift += center - (low + high) * 0.5;
    }
    if (!glm::all(glm::greaterThanEqual(low + shift, center - bed * 0.5 - 1e-8)) ||
        !glm::all(glm::lessThanEqual(high + shift, center + bed * 0.5 + 1e-8))) {
        return {
            ErrorCode::INVALID_OPTIONS, "Extrusions do not fit inside the configured build area."};
    }
    if (options.bed_shape_ == BedShape::CIRCULAR) {
        /*
         * The disk is convex. Containing the endpoint disks covers every
         * straight segment, including the widest incident variable-width bead.
         */
        for (std::size_t i = 0; i < layers.size(); ++i) {
            if (stop.stop_requested()) {
                return {ErrorCode::CANCELLED, "Cancelled during circular bed placement.", i};
            }
            for (const auto& path : layers[i].paths_) {
                for (std::size_t j = 0; j < path.points_.size(); ++j) {
                    const auto   delta = path.points_[j] + shift - center;
                    const double room  = 0.5 * (bed.x - Detail::WidthAtPoint(path, j));
                    if (room < 0.0 || glm::dot(delta, delta) > (room + 1e-8) * (room + 1e-8)) {
                        return {ErrorCode::INVALID_OPTIONS, "Extrusion exceeds circular bed.", i};
                    }
                }
            }
        }
    }
    return {};
}

/**
 * @brief Preflights all export requirements and resolves the translation on the build plate.
 * @param layers Finished deposition plan.
 * @param options Cartesian profile used for this export.
 * @param shift Receives the final XY translation.
 * @param stop Optional replay cancellation token.
 * @return Failure or NONE without emitting machine commands.
 */
SliceError Prepare(
    std::span<const Layer> layers,
    const GcodeOptions&    options,
    glm::dvec2&            shift,
    StopToken              stop = {}) noexcept {
    if (!options.IsValid()) {
        return {ErrorCode::INVALID_OPTIONS, "Invalid G-code machine profile."};
    }
    try {
        return Place(layers, options, shift, stop);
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
    Append(buffer, point.x, Detail::kPositionDecimals);
    buffer += " Y";
    Append(buffer, point.y, Detail::kPositionDecimals);
    if (filament > 0.0) {
        buffer += " E";
        Append(buffer, filament, filament < 1e-7 ? 12 : 7);
    }
    buffer += " F";
    const double feed = speed * 60.0;
    // Extremely low melt limits still require a positive, representable F command.
    Append(buffer, feed, feed < 0.1 ? 6 : 1);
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

/**
 * @brief Computes deposited area and flow-limited speed for one bead.
 * @param role Feature controlling the requested speed and flow.
 * @param first Whether the bead belongs to the bed layer.
 * @param height Layer height in millimeters.
 * @param width Actual width of the segment in millimeters.
 * @param options Machine and material settings.
 * @return Area in mm² and speed in mm/s before cooling.
 */
std::pair<double, double> BeadRate(
    PathRole            role,
    bool                first,
    double              height,
    double              width,
    const GcodeOptions& options) noexcept {
    double speed =
        first || role == PathRole::OUTER_WALL ? options.outer_speed_ : options.print_speed_;
    double flow = 1.0;
    switch (role) {
    case PathRole::BRIDGE:
        speed = options.bridge_speed_;
        flow  = options.bridge_flow_;
        break;
    case PathRole::TOP_SURFACE:
        speed = options.top_speed_;
        flow  = options.top_flow_;
        break;
    case PathRole::IRONING:
        speed = options.ironing_speed_;
        flow  = options.ironing_flow_;
        break;
    default: break;
    }
    const double area = flow * Detail::BeadArea(height, width);
    return {area, std::min(speed, options.max_flow_ / area)};
}

/**
 * @brief Keeps tuned bridge and ironing speeds and very low flow-limited feeds intact.
 * @param role Deposition feature.
 * @param speed Actual flow-limited speed in mm/s.
 * @param options Minimum allowed cooling speed fraction.
 * @return True when the segment can absorb cooling time.
 */
bool CanSlow(PathRole role, double speed, const GcodeOptions& options) noexcept {
    return role != PathRole::BRIDGE && role != PathRole::IRONING &&
           speed * options.cooling_speed_floor_ratio_ >= 0.01;
}

/**
 * @brief Sets a single layer slowdown from its actual ordered strokes, travels and retractions.
 * @param layer Validated layer of model and support paths.
 * @param order Export order including stroke reversal.
 * @param position Last emitted XY in input coordinates.
 * @param printed Whether an earlier layer deposited material.
 * @param first Whether this is the bed layer.
 * @param zSeconds Commanded duration of the incoming Z move.
 * @param options Thermal target and machine limits.
 * @return Fraction of the normal feed for eligible strokes.
 */
double CoolingScale(
    const Layer&                       layer,
    std::span<const Detail::GcodePath> order,
    glm::dvec2                         position,
    bool                               printed,
    bool                               first,
    double                             zSeconds,
    const GcodeOptions&                options) {
    double       fixed = zSeconds, adjustable = 0.0;
    bool         previousSparse = false;
    const double height         = layer.top_z_ - layer.bottom_z_;
    for (const auto& [entry, reverse] : order) {
        const auto& path   = *entry;
        const auto  start  = reverse ? path.points_.back() : path.points_.front();
        const bool  sparse = path.role_ == PathRole::SPARSE_FILL;
        fixed += glm::length(position - start) / options.travel_speed_;
        if (Detail::NeedsGcodeRetraction(
                layer, position, start, printed, previousSparse && sparse, path.width_, options)) {
            fixed += 2.0 * options.retraction_ / options.retract_speed_;
        }
        previousSparse     = sparse;
        const auto uniform = BeadRate(path.role_, first, height, path.width_, options);
        Detail::VisitExtrusionSegments(
            path, reverse, [&](glm::dvec2, glm::dvec2 end, double length, double width) {
                const auto rate = path.segment_widths_.empty()
                                      ? uniform
                                      : BeadRate(path.role_, first, height, width, options);
                (CanSlow(path.role_, rate.second, options) ? adjustable : fixed) +=
                    length / rate.second;
                position = end;
                printed  = true;
                return true;
            });
        // Commanded time is a lower bound on movement time, even before acceleration is considered.
        if (fixed + adjustable >= options.minimum_layer_seconds_) {
            return 1.0;
        }
    }
    return std::clamp(
        adjustable / (options.minimum_layer_seconds_ - fixed),
        options.cooling_speed_floor_ratio_,
        1.0);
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
 * @param output Caller-owned stream, or null for timing only.
 * @param layers Paths generated by a completed slice.
 * @param options Machine settings.
 * @param stop Optional replay cancellation token.
 * @param motion Optional receiver of moves used to predict motion time.
 * @return Failure or NONE.
 */
static SliceError ProcessGcode(
    std::ostream*          output,
    std::span<const Layer> layers,
    const GcodeOptions&    options,
    Detail::MotionTime*    motion,
    StopToken              stop = {}) noexcept {
    try {
        glm::dvec2 shift(0.0);
        const auto placement = Prepare(layers, options, shift, stop);
        if (placement.code_ != ErrorCode::NONE) {
            return placement;
        }

        // Absolute millimeter coordinates and relative filament mode are set explicitly.
        std::string buffer = "; XOS Printer Slicer\nG21\nG90\nM83\n";
        buffer.reserve(32768);
        if (options.has_heated_bed_) {
            buffer += "M140 S" + std::to_string(options.bed_temperature_) + "\n";
        }
        buffer += "M104 S" + std::to_string(options.nozzle_temperature_) + "\nG28\n";
        if (options.bed_temperature_ != 0) {
            buffer += "M190 S" + std::to_string(options.bed_temperature_) + "\n";
        }
        buffer += "M109 S" + std::to_string(options.nozzle_temperature_) + "\nM83\n";

        const double filamentArea = Detail::FilamentArea(options.filament_diameter_);
        glm::dvec2   position(0.0);
        bool         printed      = false;
        bool         finishingFan = false;
        double       previousZ    = 0.0;
        for (std::size_t i = 0; i < layers.size(); ++i) {
            if (stop.stop_requested()) {
                return {ErrorCode::CANCELLED, "Cancelled during motion planning.", i};
            }
            const auto& layer = layers[i];
            if (layer.paths_.empty()) {
                continue;
            }
            if (motion) {
                motion->Add(
                    {0, 0, layer.top_z_ - previousZ, 0},
                    std::min(options.travel_speed_, options.z_speed_),
                    true);
            }
            buffer += "; LAYER " + std::to_string(i) + "\nG0 Z";
            Append(buffer, layer.top_z_, Detail::kPositionDecimals);
            buffer += " F";
            Append(buffer, std::min(options.travel_speed_, options.z_speed_) * 60.0, 1);
            buffer += '\n';

            const double height = layer.top_z_ - layer.bottom_z_;
            const auto   order  = Detail::PlanGcodePaths(layer, position - shift, printed, options);
            const double scale  = options.minimum_layer_seconds_ > 0.0
                                      ? CoolingScale(
                                           layer,
                                           order,
                                           position - shift,
                                           printed,
                                           i == 0,
                                           (layer.top_z_ - previousZ) /
                                               std::min(options.travel_speed_, options.z_speed_),
                                           options)
                                      : 1.0;
            previousZ           = layer.top_z_;
            bool previousSparse = false;
            for (const auto& [entry, reverse] : order) {
                if (stop.stop_requested()) {
                    return {ErrorCode::CANCELLED, "Cancelled during motion replay.", i};
                }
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
                    if (motion) {
                        motion->Add({0, 0, 0, -options.retraction_}, options.retract_speed_, false);
                    }
                    AppendRetract(buffer, -options.retraction_, options);
                }
                if (motion) {
                    motion->Add(
                        glm::dvec4(first - position, 0.0, 0.0), options.travel_speed_, true);
                }
                if (output) {
                    AppendMove(buffer, first, options.travel_speed_, 0);
                }
                if (retract) {
                    if (motion) {
                        motion->Add({0, 0, 0, options.retraction_}, options.retract_speed_, false);
                    }
                    AppendRetract(buffer, options.retraction_, options);
                }
                position = first;

                const bool top  = path.role_ == PathRole::TOP_SURFACE;
                const bool iron = path.role_ == PathRole::IRONING;
                if (options.top_fan_percent_ >= 0 && finishingFan != (top || iron)) {
                    finishingFan = top || iron;
                    buffer +=
                        finishingFan
                            ? "M106 S" +
                                  std::to_string((options.top_fan_percent_ * 255 + 50) / 100) + "\n"
                            : "M107\n";
                }

                /*
                 * A closed tube repeats many equal strokes. Carry the E rounding
                 * remainder within this path so identical chords do not accumulate
                 * a systematic extrusion bias. Never transfer it to another path.
                 */
                double     filamentRemainder = 0.0;
                const auto uniform = BeadRate(path.role_, i == 0, height, path.width_, options);
                const auto emitted = Detail::VisitExtrusionSegments(
                    path, reverse, [&](glm::dvec2, glm::dvec2 end, double distance, double width) {
                        auto [area, speed] =
                            path.segment_widths_.empty()
                                ? uniform
                                : BeadRate(path.role_, i == 0, height, width, options);
                        if (scale < 1.0 && CanSlow(path.role_, speed, options)) {
                            speed *= scale;
                        }
                        if (motion) {
                            const double feed       = speed * 60.0;
                            const double resolution = feed < 0.1 ? 1e6 : 10.0;
                            const double commandSpeed =
                                std::nearbyint(feed * resolution) / (60.0 * resolution);
                            motion->Add(
                                glm::dvec4(end + shift - position, 0.0, 0.0), commandSpeed, false);
                        }
                        position = end + shift;
                        if (output) {
                            double filament = distance * area / filamentArea;
                            if (filament >= 1e-7) {
                                const double target = filament + filamentRemainder;
                                filament            = std::max(1.0, std::round(target * 1e7)) / 1e7;
                                filamentRemainder   = target - filament;
                            }
                            AppendMove(buffer, position, speed, filament);
                        }
                        printed = true;
                        if (buffer.size() >= 32768) {
                            if (output &&
                                !output->write(
                                    buffer.data(), static_cast<std::streamsize>(buffer.size()))) {
                                return false;
                            }
                            buffer.clear();
                        }
                        return true;
                    });
                if (!emitted) {
                    return {ErrorCode::IO_ERROR, "Failed writing G-code stream.", i};
                }
            }
        }
        buffer += "M107\nM104 S0\n";
        if (options.has_heated_bed_) {
            buffer += "M140 S0\n";
        }
        if (output && !output->write(buffer.data(), static_cast<std::streamsize>(buffer.size()))) {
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
 * @brief Emits the preflighted Cartesian motion sequence.
 * @param output Destination stream.
 * @param layers Planned deposition.
 * @param options Export configuration.
 * @return Structured result.
 */
SliceError WriteGcode(
    std::ostream&          output,
    std::span<const Layer> layers,
    const GcodeOptions&    options) noexcept {
    return ProcessGcode(&output, layers, options, nullptr);
}

/**
 * @brief Times the same machine moves used by the G-code writer.
 * @param layers Planned deposition.
 * @param options Export configuration.
 * @param motion Effective acceleration and cornering parameters.
 * @return Motion seconds or a structured error.
 */
std::variant<double, SliceError> EstimatePrintTime(
    std::span<const Layer> layers,
    const GcodeOptions&    options,
    const MotionProfile&   motion) noexcept {
    return EstimatePrintTime(layers, options, motion, {});
}

/**
 * @brief Replays the exporter's moves with cooperative job cancellation.
 * @param layers Complete job to time.
 * @param options Printer and material process.
 * @param motion Machine accelerations and cornering behavior.
 * @param stop Optional cancellation request.
 * @return Motion seconds or a structured error.
 */
std::variant<double, SliceError> EstimatePrintTime(
    std::span<const Layer> layers,
    const GcodeOptions&    options,
    const MotionProfile&   motion,
    StopToken              stop) noexcept {
    if (!motion.IsValid()) {
        return SliceError{
            ErrorCode::INVALID_OPTIONS, "Invalid motion acceleration or junction deviation."};
    }
    if (stop.stop_requested()) {
        return SliceError{ErrorCode::CANCELLED, "Cancelled before motion replay."};
    }
    Detail::MotionTime estimator(motion);
    const auto         error = ProcessGcode(nullptr, layers, options, &estimator, stop);
    if (error.code_ != ErrorCode::NONE) {
        return error;
    }
    const double seconds = estimator.Seconds();
    if (!std::isfinite(seconds)) {
        return SliceError{ErrorCode::INVALID_OPTIONS, "Motion duration exceeds the numeric range."};
    }
    return seconds;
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
    auto result = Detail::SliceForGcode(mesh, pipeline, options);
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
