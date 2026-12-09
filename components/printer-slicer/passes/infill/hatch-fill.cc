/**
 * @file
 * @brief Generates alternating rectilinear fill with local top and bottom shells.
 */

#include "hatch-fill.h"

#include "../../geometry/scan-line.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace XOS::PrinterSlicer::Detail {

namespace {

/**
 * @brief Restricts sparse fill to intervals covered throughout the requested shell depth.
 * @param sections Indexed sections in bed order.
 * @param layer Current layer index.
 * @param origin Local scanline origin.
 * @param direction Unit direction of a print row.
 * @param options Requested shell depths.
 * @param inner Available fill intervals.
 * @return Intervals that can receive sparse fill.
 */
Intervals FindSparse(
    std::span<const EdgeIndex> sections,
    std::size_t                layer,
    glm::dvec2                 origin,
    glm::dvec2                 direction,
    const SliceOptions&        options,
    const Intervals&           inner) {
    if (layer < options.bottom_layers_ || options.top_layers_ > sections.size() - layer - 1) {
        return {};
    }

    // Covered regions retain their sparse spacing even beside a local top surface.
    auto       sparse = inner;
    const auto end    = layer + options.top_layers_;
    for (std::size_t i = layer - options.bottom_layers_; i <= end && !sparse.empty(); ++i) {
        if (i != layer) {
            sparse = Intersect(sparse, ScanInside(sections[i], origin, direction));
        }
    }
    return sparse;
}

/**
 * @brief Selects solid spans that bridge gaps with sufficient anchoring at both ends.
 * @param solid Dense material planned on the current row.
 * @param backing Model section of the preceding layer on the same row.
 * @param width Extrusion width that determines the minimum bridge and anchor lengths.
 * @return Whole spans to print with bridge speed and flow.
 */
Intervals FindBridges(const Intervals& solid, const Intervals& backing, double width) {
    Intervals bridges;
    for (const auto span : solid) {
        const auto contact = Intersect({span}, backing);
        if (contact.size() < 2 || contact.front().x > span.x + 1e-8 ||
            contact.back().y < span.y - 1e-8) {
            continue;
        }
        bool viable     = true;
        bool crossesGap = false;
        for (std::size_t i = 1; i < contact.size(); ++i) {
            const double gap = contact[i].x - contact[i - 1].y;
            if (gap >= width) {
                crossesGap = true;
                viable &= contact[i - 1].y - contact[i - 1].x >= width &&
                          contact[i].y - contact[i].x >= width;
            }
        }
        if (viable && crossesGap) {
            bridges.push_back(span);
        }
    }
    return bridges;
}

/**
 * @brief Projects the section bounding box onto a hatch normal.
 * @param section Nonempty section index containing its overall box.
 * @param normal Unit direction across the hatch rows.
 * @return Low and high projected coordinates in local millimeters.
 */
glm::dvec2 RowBounds(const EdgeIndex& section, glm::dvec2 normal) noexcept {
    const auto&      box = section.boxes_[1];
    const glm::dvec2 low{box[normal.x < 0].x, box[normal.y < 0].y};
    const glm::dvec2 high{box[normal.x >= 0].x, box[normal.y >= 0].y};
    return {glm::dot(low, normal), glm::dot(high, normal)};
}

/**
 * @brief Scores a direction by sampled two-sided bridge coverage and unsupported span lengths.
 * @param current Current section and fill domain.
 * @param previous Model section underneath.
 * @param direction Unit direction along the sampled rows.
 * @param clearance Chosen distance from the model walls.
 * @param width Width of one deposited bead in millimeters.
 * @param stop Cooperative cancellation.
 * @return Estimated bridge area, weighted in favor of shorter spans.
 */
double ScoreBridges(
    const EdgeIndex& current,
    const EdgeIndex& previous,
    glm::dvec2       direction,
    double           clearance,
    double           width,
    std::stop_token  stop) {
    constexpr int kSamples = 12;
    const auto    normal   = Left(direction);
    const auto    bounds   = RowBounds(current, normal);
    const double  step     = (bounds.y - bounds.x) / kSamples;
    double        score    = 0.0;
    for (int i = 0; i < kSamples && !stop.stop_requested(); ++i) {
        const auto start = normal * (bounds.x + (i + 0.5) * step);
        const auto inner = ScanEroded(current, start, direction, clearance);
        if (inner.empty()) {
            continue;
        }

        // Count only unsupported spans that the actual hatch can anchor at both ends.
        const auto backing = ScanInside(previous, start, direction);
        const auto bridges = FindBridges(inner, backing, width);
        for (const auto gap : Subtract(bridges, backing)) {
            const double length = gap.y - gap.x;
            score += length / (1.0 + length / (width * 20.0));
        }
    }
    return score * step;
}

/**
 * @brief Chooses an anchored hatch direction on layers with a significant geometry change.
 * @param current Current layer boundaries.
 * @param previous Boundaries of the preceding layer.
 * @param preferred Configured hatch direction for this layer.
 * @param clearance Distance to leave for walls.
 * @param width Width of one deposited bead.
 * @param stop Cooperative cancellation.
 * @return Preferred direction when no alternative measurably improves the anchor score.
 */
glm::dvec2 SelectBridgeDirection(
    const EdgeIndex& current,
    const EdgeIndex& previous,
    glm::dvec2       preferred,
    double           clearance,
    double           width,
    std::stop_token  stop) {
    // Identical layer envelopes and areas are common in long prism-like sections.
    if (previous.edges_.empty() ||
        (std::abs(current.material_area_ - previous.material_area_) < width * width &&
         glm::length(current.boxes_[1][0] - previous.boxes_[1][0]) < 0.5 * width &&
         glm::length(current.boxes_[1][1] - previous.boxes_[1][1]) < 0.5 * width)) {
        return preferred;
    }

    const auto                      normal = Left(preferred);
    const std::array<glm::dvec2, 7> alternatives{
        normal,
        glm::normalize(preferred + normal),
        glm::normalize(preferred - normal),
        glm::dvec2(1.0, 0.0),
        glm::dvec2(0.0, 1.0),
        glm::normalize(glm::dvec2(1.0, 1.0)),
        glm::normalize(glm::dvec2(1.0, -1.0))};
    auto   direction = preferred;
    double best      = ScoreBridges(current, previous, direction, clearance, width, stop);
    for (std::size_t i = 0; i < alternatives.size() && !stop.stop_requested(); ++i) {
        const auto candidate  = alternatives[i];
        const auto equivalent = [&](glm::dvec2 tested) {
            return std::abs(glm::dot(candidate, tested)) >= 1.0 - 1e-12;
        };
        if (equivalent(preferred) ||
            std::any_of(alternatives.begin(), alternatives.begin() + i, equivalent)) {
            continue;
        }
        const double score = ScoreBridges(current, previous, candidate, clearance, width, stop);
        if (score > best + 0.5 * width * width) {
            best      = score;
            direction = candidate;
        }
    }
    return direction;
}

/**
 * @brief Appends a row of extrusion segments in one of the two scan directions.
 * @param ranges Ordered occupied intervals.
 * @param start Local line origin translated to input coordinates.
 * @param direction Unit direction of the scanline.
 * @param reverse Whether to reverse the row to shorten travel.
 * @param role Extrusion role assigned to the row.
 * @param options Width and path budget.
 * @param layer Destination receiving open extrusion paths.
 * @return False if the path budget was exhausted.
 */
bool AppendFill(
    const Intervals&    ranges,
    glm::dvec2          start,
    glm::dvec2          direction,
    bool                reverse,
    PathRole            role,
    const SliceOptions& options,
    Layer&              layer) {
    for (std::size_t i = 0; i < ranges.size(); ++i) {
        const auto span = ranges[reverse ? ranges.size() - 1 - i : i];
        if (span.y - span.x < 1e-6) {
            continue;
        }
        if (layer.paths_.size() >= options.max_paths_per_layer_) {
            return false;
        }
        const auto a = start + direction * span.x;
        const auto b = start + direction * span.y;
        layer.paths_.push_back({
            {reverse ? b : a, reverse ? a : b},
            role, options.line_width_, false
        });
    }
    return true;
}

}

/**
 * @brief Clips print rows to inset intervals and selects solid or sparse extrusion by coverage.
 * @param sections Raw planar geometry in layer order.
 * @param layerIndex Current layer index.
 * @param origin Translation to input XY.
 * @param options Infill and shell parameters.
 * @param pitch Spacing of solid extrusion lines in millimeters.
 * @param stop Cooperative cancellation.
 * @param layer Path destination.
 * @return Failure or NONE.
 */
SliceError HatchFill(
    std::span<const EdgeIndex> sections,
    std::size_t                layerIndex,
    glm::dvec2                 origin,
    const SliceOptions&        options,
    double                     pitch,
    std::stop_token            stop,
    Layer&                     layer) {
    const auto& current = sections[layerIndex];
    if (current.edges_.empty() || (options.infill_density_ == 0.0 && options.top_layers_ == 0 &&
                                   options.bottom_layers_ == 0)) {
        return {};
    }

    const double angle =
        (std::remainder(options.infill_angle_, 180.0) + (layerIndex % 2 == 0 ? 0.0 : 90.0)) *
        std::numbers::pi / 180.0;
    // The wall nearest the fill and the fill endpoint are separated by one bead pitch.
    const double clearance =
        options.line_width_ * 0.5 + static_cast<double>(options.wall_count_) * pitch;
    const glm::dvec2 preferred{std::cos(angle), std::sin(angle)};
    const auto       direction =
        options.detect_bridges_ && options.auto_bridge_direction_ && layerIndex > 0
                  ? SelectBridgeDirection(
                  current,
                  sections[layerIndex - 1],
                  preferred,
                  clearance,
                  options.line_width_,
                  stop)
                  : preferred;
    const auto normal = Left(direction);
    const auto bounds = RowBounds(current, normal);
    const auto first  = static_cast<std::int64_t>(std::ceil(bounds.x / pitch - 0.5));
    const auto last   = static_cast<std::int64_t>(std::floor(bounds.y / pitch - 0.5));
    if (last - first > static_cast<std::int64_t>(options.max_paths_per_layer_) * 16) {
        return {ErrorCode::RESOURCE_LIMIT, "Hatch row limit exceeded."};
    }

    for (auto row = first; row <= last; ++row) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while generating infill."};
        }
        const double phase      = static_cast<double>(row);
        const double density    = options.infill_density_;
        const bool   emitSparse = std::floor((phase + 1.0) * density) > std::floor(phase * density);
        if (!emitSparse && options.top_layers_ == 0 && options.bottom_layers_ == 0) {
            continue;
        }
        const auto start = normal * ((phase + 0.5) * pitch);
        const auto inner = ScanEroded(current, start, direction, clearance);
        if (inner.empty()) {
            continue;
        }

        // Density one is entirely solid, so adjacent-layer classification is unnecessary.
        auto      sparse = density < 1.0
                               ? FindSparse(sections, layerIndex, start, direction, options, inner)
                               : Intervals{};
        auto      solid  = Subtract(inner, sparse);
        Intervals bridges;
        if (options.detect_bridges_ && layerIndex > 0) {
            const auto backing = ScanInside(sections[layerIndex - 1], start, direction);
            bridges            = FindBridges(inner, backing, options.line_width_);
            if (!bridges.empty()) {
                solid  = Subtract(solid, bridges);
                sparse = Subtract(sparse, bridges);
            }
        }
        const bool reverse = (row - first) % 2 != 0;
        if (!AppendFill(
                solid, start + origin, direction, reverse, PathRole::SOLID_FILL, options, layer) ||
            !AppendFill(
                bridges, start + origin, direction, reverse, PathRole::BRIDGE, options, layer) ||
            (emitSparse && !AppendFill(
                               sparse,
                               start + origin,
                               direction,
                               reverse,
                               PathRole::SPARSE_FILL,
                               options,
                               layer))) {
            return {ErrorCode::RESOURCE_LIMIT, "Infill path limit exceeded."};
        }
    }
    return {};
}

}
