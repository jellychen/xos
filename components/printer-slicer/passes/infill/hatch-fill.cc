/**
 * @file
 * @brief Generates alternating rectilinear fill with local top and bottom shells.
 */

#include "hatch-fill.h"

#include "../../geometry/scan-line.h"
#include "../../geometry/segment-distance.h"
#include "../../geometry/ring-index.h"
#include "../../geometry/same-outlines.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <numeric>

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
 * @param anchor Optional finite bridge overlap on each ledge.
 * @param includeShortGaps Require end anchoring even for sub-bead gaps during cavity substitution.
 * @return Whole spans to print with bridge speed and flow.
 */
Intervals FindBridges(
    const Intervals& solid,
    const Intervals& backing,
    double           width,
    double           anchor           = 0.0,
    bool             includeShortGaps = false) {
    Intervals    bridges;
    const double overlap    = std::max(width, anchor);
    const double minimumGap = includeShortGaps ? 1e-7 : width;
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
            if (gap >= minimumGap) {
                crossesGap = true;
                viable &= contact[i - 1].y - contact[i - 1].x + 1e-8 >= overlap &&
                          contact[i].y - contact[i].x + 1e-8 >= overlap;
            }
        }
        if (viable && crossesGap) {
            if (anchor == 0.0) {
                bridges.push_back(span);
                continue;
            }
            for (std::size_t i = 1; i < contact.size(); ++i) {
                const auto left = contact[i - 1], right = contact[i];
                if (right.x - left.y < minimumGap) {
                    continue;
                }
                const glm::dvec2 run{
                    std::max(left.x, left.y - overlap), std::min(right.y, right.x + overlap)};
                if (!bridges.empty() && bridges.back().y >= run.x) {
                    bridges.back().y = std::max(bridges.back().y, run.y);
                } else {
                    bridges.push_back(run);
                }
            }
        }
    }
    return bridges;
}

/**
 * @brief Projects the section bounding box onto a hatch normal.
 * @param box Bounds of the region being hatched.
 * @param normal Unit direction across the hatch rows.
 * @return Low and high projected coordinates in local millimeters.
 */
glm::dvec2 RowBounds(const Bounds& box, glm::dvec2 normal) noexcept {
    const glm::dvec2 low{box[normal.x < 0].x, box[normal.y < 0].y};
    const glm::dvec2 high{box[normal.x >= 0].x, box[normal.y >= 0].y};
    return {glm::dot(low, normal), glm::dot(high, normal)};
}

/**
 * @brief Tests whether the entire skin window has unchanged polygon boundaries.
 * @param layers Deposition layers with immutable contours.
 * @param index Current layer.
 * @param options Requested top and bottom shell depths.
 * @return True if the entire layer can be processed as sparse interior.
 */
[[nodiscard]] bool
IsUniformCore(std::span<const Layer> layers, std::size_t index, const SliceOptions& options) {
    if (!options.continuous_infill_ || options.infill_density_ <= 0.0 ||
        options.infill_density_ >= 1.0 || index < options.bottom_layers_ ||
        options.top_layers_ >= layers.size() - index || index == 0) {
        return false;
    }
    /*
     * Separate islands can have different printable widths. Retain the normal
     * local classifier so a narrow island never loses its interior to a wider one.
     */
    if (std::count_if(
            layers[index].contours_.begin(),
            layers[index].contours_.end(),
            [](const Contour& ring) { return !ring.hole_; }) != 1) {
        return false;
    }
    const auto first = std::min(index - 1, index - options.bottom_layers_);
    for (std::size_t i = first; i <= index + options.top_layers_; ++i) {
        if (i != index && !SameOutlines(layers[index], layers[i])) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Checks a proposed interior connector between two eroded scan rows.
 * @param section Current model index including hole boundaries.
 * @param a End of preceding row.
 * @param b Start of next row.
 * @param clearance Required distance from the original boundaries in mm.
 * @return True when the complete segment stays in the eroded interior.
 */
[[nodiscard]] bool
CanConnect(const EdgeIndex& section, glm::dvec2 a, glm::dvec2 b, double clearance) {
    const auto   low   = glm::min(a, b) - glm::dvec2(clearance);
    const auto   high  = glm::max(a, b) + glm::dvec2(clearance);
    const double inset = clearance - 1e-8;
    bool         clear = true;
    VisitEdges(
        section,
        [&](const Bounds& box) {
            return clear && glm::all(glm::lessThanEqual(low, box[1])) &&
                   glm::all(glm::lessThanEqual(box[0], high));
        },
        [&](const Edge& edge) {
            if (SegmentDistanceSquared(a, b, edge.a_, edge.b_) < inset * inset) {
                clear = false;
            }
        });
    return clear;
}

/**
 * @brief Sweeps a uniform sparse core with alternating, optionally wider connected strokes.
 * @param section Model edge hierarchy.
 * @param index Current layer number for alternating directions.
 * @param origin Translation from local to input XY.
 * @param options Wall and sparse row controls.
 * @param pitch Effective pitch of the regular deposited bead in mm.
 * @param stop Cooperative cancellation.
 * @param layer Destination for continuous polylines.
 * @return NONE or an interrupted or over-budget hatch.
 */
[[nodiscard]] SliceError HatchCore(
    const EdgeIndex&    section,
    std::size_t         index,
    glm::dvec2          origin,
    const SliceOptions& options,
    double              pitch,
    StopToken           stop,
    Layer&              layer) {
    const double angle = (std::remainder(options.infill_angle_, 180.0) + 90.0 * (index % 2)) *
                         std::numbers::pi / 180.0;
    const glm::dvec2 axis{std::cos(angle), std::sin(angle)};
    const auto       normal = Left(axis);
    const auto       bounds = RowBounds(section.boxes_[1], normal);
    const double     width  = std::max(options.line_width_, options.sparse_line_width_);
    const double     inset  = 0.5 * width + options.wall_count_ * pitch;
    const double     step   = (pitch + (width - options.line_width_)) / options.infill_density_;
    const double     half   = std::floor((bounds.y - bounds.x) * 0.5 / step);
    if (half > static_cast<double>(options.max_paths_per_layer_) * 8.0) {
        return {ErrorCode::RESOURCE_LIMIT, "Continuous hatch exceeds the row budget.", index};
    }

    /*
     * Center a row on the section. Only join consecutive single spans and
     * reject a connector spanning a large lateral jump or passing a hole.
     */
    bool       connected = false;
    glm::dvec2 previous(0.0);
    for (auto row = -static_cast<std::int64_t>(half); row <= static_cast<std::int64_t>(half);
         ++row) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled during continuous infill.", index};
        }
        const auto start = normal * (std::midpoint(bounds.x, bounds.y) + (row ? row * step : 0.0));
        const auto spans = ScanEroded(section, start, axis, inset);
        const bool reverse = row % 2 != 0;
        bool       single  = spans.size() == 1;
        for (const auto span : spans) {
            if (span.y - span.x < 1e-5) {
                single = false;
                continue;
            }
            const auto a = start + axis * (reverse ? span.y : span.x);
            const auto b = start + axis * (reverse ? span.x : span.y);
            if (connected && single && glm::length(a - previous) <= 1.6 * step &&
                CanConnect(section, previous, a, inset)) {
                auto& points = layer.paths_.back().points_;
                points.push_back(origin + a);
                points.push_back(origin + b);
            } else {
                if (layer.paths_.size() >= options.max_paths_per_layer_) {
                    return {
                        ErrorCode::RESOURCE_LIMIT, "Continuous infill path limit exceeded.", index};
                }
                layer.paths_.push_back({
                    {origin + a, origin + b},
                    PathRole::SPARSE_FILL, width, false
                });
            }
            previous = b;
        }
        connected = single;
    }
    return {};
}

/**
 * @brief Clips an infill row to its assigned bridge region.
 * @param box Local XY limits of the region.
 * @param start Scan origin in local coordinates.
 * @param direction Unit row direction.
 * @param ranges Intervals previously inset from actual model boundaries.
 * @return Intervals within the half-open processing region.
 */
Intervals ClipRegion(const Bounds& box, glm::dvec2 start, glm::dvec2 direction, Intervals ranges) {
    glm::dvec2 interval{
        -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity()};
    for (int axis = 0; axis < 2; ++axis) {
        if (std::abs(direction[axis]) < 1e-12) {
            if (start[axis] < box[0][axis] || start[axis] >= box[1][axis]) {
                return {};
            }
        } else {
            const double a = (box[0][axis] - start[axis]) / direction[axis],
                         b = (box[1][axis] - start[axis]) / direction[axis];
            interval.x     = std::max(interval.x, std::min(a, b));
            interval.y     = std::min(interval.y, std::max(a, b));
        }
    }
    if (interval.y <= interval.x) {
        return {};
    }
    return Intersect(ranges, {interval});
}

/**
 * @brief Scores a direction by sampled two-sided bridge coverage and unsupported span lengths.
 * @param current Current section and fill domain.
 * @param previous Model section underneath.
 * @param region Local window for the candidate bridge zone.
 * @param direction Unit direction along the sampled rows.
 * @param clearance Chosen distance from the model walls.
 * @param width Width of one deposited bead in millimeters.
 * @param anchor Required model overlap at each end.
 * @param stop Cooperative cancellation.
 * @return Estimated bridge area, weighted in favor of shorter spans.
 */
double ScoreBridges(
    const EdgeIndex& current,
    const EdgeIndex& previous,
    const Bounds&    region,
    glm::dvec2       direction,
    double           clearance,
    double           width,
    double           anchor,
    StopToken        stop) {
    constexpr int kSamples = 12;
    const auto    normal   = Left(direction);
    const auto    bounds   = RowBounds(region, normal);
    const double  step     = (bounds.y - bounds.x) / kSamples;
    double        score    = 0.0;
    for (int i = 0; i < kSamples && !stop.stop_requested(); ++i) {
        const auto start = normal * (bounds.x + (i + 0.5) * step);
        const auto inner =
            ClipRegion(region, start, direction, ScanEroded(current, start, direction, clearance));
        if (inner.empty()) {
            continue;
        }

        // Count only unsupported spans that the actual hatch can anchor at both ends.
        const auto backing = ScanInside(previous, start, direction);
        const auto bridges = FindBridges(inner, backing, width, anchor);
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
 * @param region Local window for scoring.
 * @param preferred Configured hatch direction for this layer.
 * @param clearance Distance to leave for walls.
 * @param width Width of one deposited bead.
 * @param anchor Required model overlap at each end.
 * @param stop Cooperative cancellation.
 * @return Preferred direction when no alternative measurably improves the anchor score.
 */
glm::dvec2 SelectBridgeDirection(
    const EdgeIndex& current,
    const EdgeIndex& previous,
    const Bounds&    region,
    glm::dvec2       preferred,
    double           clearance,
    double           width,
    double           anchor,
    StopToken        stop) {
    if (previous.edges_.empty()) {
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
    double best =
        ScoreBridges(current, previous, region, direction, clearance, width, anchor, stop);
    for (std::size_t i = 0; i < alternatives.size() && !stop.stop_requested(); ++i) {
        const auto candidate  = alternatives[i];
        const auto equivalent = [&](glm::dvec2 tested) {
            return std::abs(glm::dot(candidate, tested)) >= 1.0 - 1e-12;
        };
        if (equivalent(preferred) ||
            std::any_of(alternatives.begin(), alternatives.begin() + i, equivalent)) {
            continue;
        }
        const double score =
            ScoreBridges(current, previous, region, candidate, clearance, width, anchor, stop);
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

/**
 * @brief Removes material under the next model slice from a prospective top finishing stroke.
 * @param available Intervals already inside the current skin.
 * @param upper Next indexed section, or null above the final layer.
 * @param start Local row origin.
 * @param direction Unit stroke direction.
 * @param radius Half the finishing bead width for clearance from the next section.
 * @return Intervals exposed to air across the entire bead.
 */
Intervals Exposed(
    const Intervals& available,
    const EdgeIndex* upper,
    glm::dvec2       start,
    glm::dvec2       direction,
    double           radius) {
    if (!upper || available.empty() || upper->edges_.empty()) {
        return available;
    }
    auto exposed = Subtract(available, ScanInside(*upper, start, direction));
    return Subtract(
        exposed,
        ScanCapsules(*upper, start, direction, {available.front().x, available.back().y}, radius));
}

}

/**
 * @brief Clips print rows to inset intervals and selects solid or sparse extrusion by coverage.
 * @param current Connected material geometry for this island.
 * @param region Bounds assigned to this bridge direction.
 * @param chooseDirection Enable bridge direction scoring after a geometry change.
 * @param sections Raw planar geometry in layer order.
 * @param layerIndex Current layer index.
 * @param origin Translation to input XY.
 * @param options Infill and shell parameters.
 * @param pitch Spacing of solid extrusion lines in millimeters.
 * @param stop Cooperative cancellation.
 * @param layer Path destination.
 * @return Failure or NONE.
 */
static SliceError HatchRegion(
    const EdgeIndex&           current,
    const Bounds&              region,
    bool                       chooseDirection,
    std::span<const EdgeIndex> sections,
    std::size_t                layerIndex,
    glm::dvec2                 origin,
    const SliceOptions&        options,
    double                     pitch,
    StopToken                  stop,
    Layer&                     layer) {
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
    const auto       direction = chooseDirection ? SelectBridgeDirection(
                                                 current,
                                                 sections[layerIndex - 1],
                                                 region,
                                                 preferred,
                                                 clearance,
                                                 options.line_width_,
                                                 options.bridge_anchor_mm_,
                                                 stop)
                                                 : preferred;
    const auto       normal    = Left(direction);
    const auto       bounds    = RowBounds(region, normal);
    const auto       first     = static_cast<std::int64_t>(std::ceil(bounds.x / pitch - 0.5));
    const auto       last      = static_cast<std::int64_t>(std::floor(bounds.y / pitch - 0.5));
    if (last - first > static_cast<std::int64_t>(options.max_paths_per_layer_) * 16) {
        return {ErrorCode::RESOURCE_LIMIT, "Hatch row limit exceeded."};
    }

    const EdgeIndex* upper = layerIndex + 1 < sections.size() ? &sections[layerIndex + 1] : nullptr;
    bool             hasTop = false;
    const bool       finish =
        options.top_layers_ && (options.finish_top_surfaces_ || options.iron_top_surfaces_);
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
        const auto inner =
            ClipRegion(region, start, direction, ScanEroded(current, start, direction, clearance));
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
            bridges            = FindBridges(
                inner,
                backing,
                options.line_width_,
                options.bridge_anchor_mm_,
                options.cavity_bridge_span_mm_ > 0.0);
            if (!bridges.empty()) {
                solid  = Subtract(solid, bridges);
                sparse = Subtract(sparse, bridges);
            }
        }
        if (finish) {
            const auto top = Exposed(solid, upper, start, direction, options.line_width_ * 0.5);
            hasTop |= !top.empty();
            solid = Subtract(solid, top);
            if (!AppendFill(
                    top, start + origin, direction, false, PathRole::TOP_SURFACE, options, layer)) {
                return {ErrorCode::RESOURCE_LIMIT, "Top-surface path limit exceeded."};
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
    if (hasTop && options.iron_top_surfaces_) {
        // A finer raster skims deposited skin. Keep bridges on their structural pass only.
        const double step      = pitch * 0.25;
        const auto   firstIron = static_cast<std::int64_t>(std::ceil(bounds.x / step - 0.5));
        const auto   lastIron  = static_cast<std::int64_t>(std::floor(bounds.y / step - 0.5));
        for (auto row = firstIron; row <= lastIron; ++row) {
            if (stop.stop_requested()) {
                return {ErrorCode::CANCELLED, "Cancelled while finishing top surfaces."};
            }
            const auto start = normal * ((static_cast<double>(row) + 0.5) * step);
            auto       skin  = ClipRegion(
                region, start, direction, ScanEroded(current, start, direction, clearance));
            if (layerIndex && options.detect_bridges_ && !skin.empty()) {
                skin = Subtract(
                    skin,
                    FindBridges(
                        skin,
                        ScanInside(sections[layerIndex - 1], start, direction),
                        options.line_width_,
                        options.bridge_anchor_mm_,
                        options.cavity_bridge_span_mm_ > 0.0));
            }
            const auto top = Exposed(skin, upper, start, direction, options.line_width_ * 0.5);
            if (!AppendFill(
                    top, start + origin, direction, false, PathRole::IRONING, options, layer)) {
                return {ErrorCode::RESOURCE_LIMIT, "Ironing path limit exceeded."};
            }
        }
    }
    return {};
}

/**
 * @brief Splits a connected roof only through space between independently anchored openings.
 * @param openings Projected void bounds including the required anchoring margins.
 * @param region Available tile covering this portion of the material island.
 * @param result Destination for nonoverlapping regions.
 * @param depth Remaining split depth before the region uses a shared bridge direction.
 */
static void PartitionOpenings(
    std::span<Bounds>    openings,
    Bounds               region,
    std::vector<Bounds>& result,
    int                  depth = std::numeric_limits<std::size_t>::digits) {
    if (depth > 0 && openings.size() >= 2) {
        for (int axis = 0; axis < 2; ++axis) {
            std::ranges::sort(openings, {}, [axis](const Bounds& b) { return b[0][axis]; });
            double      end = openings.front()[1][axis], cut = 0.0;
            std::size_t split = 0;
            for (std::size_t i = 1; i < openings.size(); ++i) {
                const auto balance = std::min(i, openings.size() - i);
                if (openings[i][0][axis] > end &&
                    balance > std::min(split, openings.size() - split)) {
                    split = i;
                    cut   = std::midpoint(end, openings[i][0][axis]);
                }
                end = std::max(end, openings[i][1][axis]);
            }
            if (split) {
                auto low = region, high = region;
                low[1][axis] = high[0][axis] = cut;
                PartitionOpenings(openings.first(split), low, result, depth - 1);
                PartitionOpenings(openings.subspan(split), high, result, depth - 1);
                return;
            }
        }
    }
    result.push_back(region);
}

/**
 * @brief Selects independent bridge directions for material islands on the same layer.
 * @param sections Whole-job backing and skin coverage.
 * @param layerIndex Current deposition index.
 * @param origin Translation from local XY to input XY.
 * @param options Shell, bridge and finishing options.
 * @param pitch Solid hatch spacing in millimeters.
 * @param stop Cooperative cancellation.
 * @param layer Current islands and output paths.
 * @param layers Layer schedule with immutable contours, indexed in bed order.
 * @return Failure or NONE.
 */
SliceError HatchFill(
    std::span<const EdgeIndex> sections,
    std::size_t                layerIndex,
    glm::dvec2                 origin,
    const SliceOptions&        options,
    double                     pitch,
    StopToken                  stop,
    Layer&                     layer,
    std::span<const Layer>     layers) {
    const Layer* lower   = layerIndex ? &layers[layerIndex - 1] : nullptr;
    const auto&  rings   = layer.contours_;
    const auto&  current = sections[layerIndex];
    if (current.edges_.empty()) {
        return {};
    }
    if (IsUniformCore(layers, layerIndex, options)) {
        const auto before = layer.paths_.size();
        auto       status = HatchCore(current, layerIndex, origin, options, pitch, stop, layer);
        if (status.code_ != ErrorCode::NONE || before != layer.paths_.size()) {
            return status;
        }
    }
    const bool chooseDirection = lower && options.auto_bridge_direction_ &&
                                 options.detect_bridges_ && !SameOutlines(layer, *lower);
    if (!chooseDirection) {
        return HatchRegion(
            current,
            current.boxes_[1],
            false,
            sections,
            layerIndex,
            origin,
            options,
            pitch,
            stop,
            layer);
    }
    const auto fillIsland = [&](const EdgeIndex& island) -> SliceError {
        const auto&         box = island.boxes_[1];
        std::vector<Bounds> openings;
        {
            for (const auto& ring : lower->contours_) {
                if (!ring.hole_) {
                    continue;
                }
                Bounds bounds{ring.points_.front() - origin, ring.points_.front() - origin};
                for (const auto point : ring.points_) {
                    bounds[0] = glm::min(bounds[0], point - origin);
                    bounds[1] = glm::max(bounds[1], point - origin);
                }
                const auto center = 0.5 * (bounds[0] + bounds[1]);
                if (glm::all(glm::greaterThanEqual(bounds[0], box[0])) &&
                    glm::all(glm::lessThanEqual(bounds[1], box[1])) && Contains(island, center) &&
                    !Contains(sections[layerIndex - 1], center)) {
                    const double margin = std::max(options.line_width_, options.bridge_anchor_mm_);
                    openings.push_back({bounds[0] - margin, bounds[1] + margin});
                }
            }
        }
        std::vector<Bounds> regions;
        PartitionOpenings(openings, box, regions);
        for (const auto& region : regions) {
            const auto status = HatchRegion(
                island, region, true, sections, layerIndex, origin, options, pitch, stop, layer);
            if (status.code_ != ErrorCode::NONE) {
                return status;
            }
        }
        return {};
    };
    if (std::count_if(rings.begin(), rings.end(), [](const Contour& ring) { return !ring.hole_; }) <
        2) {
        return fillIsland(current);
    }
    const RingIndex    owners(rings);
    std::vector<Layer> islands(rings.size());
    for (std::size_t i = 0; i < rings.size(); ++i) {
        const auto parent = rings[i].hole_ ? owners.FindContaining(rings[i].points_.front(), i) : i;
        if (parent == kNoContour) {
            return {ErrorCode::INVALID_CONTOUR, "Bridge island has an unowned hole.", layerIndex};
        }
        islands[parent].contours_.push_back(rings[i]);
    }
    for (auto& island : islands) {
        if (island.contours_.empty()) {
            continue;
        }
        EdgeIndex region;
        auto      status = IndexContours(island, origin, stop, region);
        if (status.code_ == ErrorCode::NONE) {
            status = fillIsland(region);
        }
        if (status.code_ != ErrorCode::NONE) {
            return status;
        }
    }
    return {};
}

}
