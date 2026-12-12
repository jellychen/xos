/**
 * @file
 * @brief Finds shorter travel sequences for adjacent open infill strokes.
 */

#include "plan-gcode-paths.h"
#include "../geometry/extrusion-segments.h"

#include "../geometry/segment-distance.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include <glm/geometric.hpp>

namespace XOS::PrinterSlicer::Detail {

namespace {

/**
 * @brief Bounds the nearest-neighbor search cost even on dense sections.
 */
constexpr std::size_t kWindow = 96;

/**
 * @brief Tests whether a path is safe to reorder or reverse in a same-role batch.
 * @param path Existing validated extrusion path.
 * @param options Independent switches for support and model travel.
 * @return True for an eligible two-point open stroke.
 */
bool CanReorder(const Toolpath& path, const GcodeOptions& options) noexcept {
    const bool enabled =
        IsSupport(path.role_)
            ? options.optimize_support_travel_
            : (options.optimize_hatch_travel_ &&
               (path.role_ == PathRole::SOLID_FILL || path.role_ == PathRole::SPARSE_FILL));
    return enabled && !path.closed_ && path.points_.size() == 2 &&
           glm::length(path.points_[1] - path.points_[0]) >= kMinExtrusionMove;
}

/**
 * @brief Proves a short travel lies inside the model and stays away from exterior and hole
 * boundaries.
 * @param layer Source contours oriented by the slice.
 * @param from Previous extrusion endpoint in input XY.
 * @param to Next extrusion start in input XY.
 * @param width Width of the upcoming infill stroke.
 * @return True when this travel can omit an infill retraction.
 */
bool HasEnclosedTravel(const Layer& layer, glm::dvec2 from, glm::dvec2 to, double width) {
    constexpr double kMaxDistance = 8.0;
    const auto       travel       = to - from;
    if (glm::dot(travel, travel) > kMaxDistance * kMaxDistance) {
        return false;
    }
    const double clearance = std::max(0.5, width);
    const auto   low       = glm::min(from, to) - glm::dvec2(clearance);
    const auto   high      = glm::max(from, to) + glm::dvec2(clearance);
    const auto   middle    = from + travel * 0.5;
    bool         inside    = false;
    for (const auto& contour : layer.contours_) {
        const auto& ring = contour.points_;
        for (std::size_t i = 0; i < ring.size(); ++i) {
            const auto a = ring[i];
            const auto b = ring[(i + 1) % ring.size()];
            if (!std::isfinite(a.x) || !std::isfinite(a.y)) {
                return false;
            }
            if ((a.y > middle.y) != (b.y > middle.y)) {
                const double t = (middle.y - a.y) / (b.y - a.y);
                inside ^= std::lerp(a.x, b.x, t) > middle.x;
            }
            if (glm::all(glm::lessThanEqual(low, glm::max(a, b))) &&
                glm::all(glm::lessThanEqual(glm::min(a, b), high)) &&
                Detail::SegmentDistanceSquared(from, to, a, b) < clearance * clearance) {
                return false;
            }
        }
    }
    return inside;
}

/**
 * @brief Maximum movable strokes for the exact subset search.
 */
constexpr std::size_t kExact = 7;

/**
 * @brief Maximum number of orientations in the exact search.
 */
constexpr std::size_t kOrientations = 2 * kExact;

/**
 * @brief Searches all permutations and orientations of a small run with a fixed exit stroke.
 * @param paths Open strokes sharing a single feature role.
 * @param position Entry position in input coordinates.
 * @param cost Callable measuring the actual cost of moving to an oriented stroke.
 * @param route Destination array sized for every stroke.
 */
template <typename Cost>
void SolveExact(
    std::span<const Toolpath> paths,
    glm::dvec2                position,
    const Cost&               cost,
    std::span<GcodePath>      route) {
    const auto        movable      = paths.size() - 1;
    const std::size_t all          = (std::size_t{1} << movable) - 1;
    const auto        orientations = movable * 2;
    std::array<std::array<double, kOrientations>, kOrientations> transitions{};
    std::array<double, kOrientations>                            entries{};
    std::array<double, kOrientations>                            exits{};
    for (std::size_t i = 0; i < orientations; ++i) {
        const bool  reverse = i % 2 != 0;
        const auto& path    = paths[i / 2];
        entries[i]          = cost(position, path, reverse, true);
        exits[i]            = cost(path.points_[!reverse], paths.back(), false, false);
        for (std::size_t j = 0; j < orientations; ++j) {
            transitions[i][j] = cost(path.points_[!reverse], paths[j / 2], j % 2 != 0, false);
        }
    }

    // A state records the visited set and the orientation of its last stroke.
    std::array<double, (std::size_t{1} << kExact) * kOrientations> costs;
    costs.fill(std::numeric_limits<double>::infinity());
    std::array<std::uint8_t, costs.size()> previous{};
    const auto                             state = [](std::size_t mask, std::size_t last) {
        return mask * kOrientations + last;
    };
    for (std::size_t last = 0; last < orientations; ++last) {
        costs[state(std::size_t{1} << (last / 2), last)] = entries[last];
    }
    for (std::size_t mask = 1; mask < all; ++mask) {
        for (std::size_t last = 0; last < orientations; ++last) {
            const double prefix = costs[state(mask, last)];
            if (!std::isfinite(prefix)) {
                continue;
            }
            for (std::size_t next = 0; next < orientations; ++next) {
                const auto bit = std::size_t{1} << (next / 2);
                if ((mask & bit) != 0) {
                    continue;
                }
                const auto   slot      = state(mask | bit, next);
                const double candidate = prefix + transitions[last][next];
                if (candidate < costs[slot]) {
                    costs[slot]    = candidate;
                    previous[slot] = static_cast<std::uint8_t>(last);
                }
            }
        }
    }

    std::size_t last = 0;
    double      best = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < orientations; ++i) {
        const double candidate = costs[state(all, i)] + exits[i];
        if (candidate < best) {
            best = candidate;
            last = i;
        }
    }
    auto mask = all;
    for (std::size_t i = movable; i-- > 0;) {
        route[i]               = {&paths[last / 2], last % 2 != 0};
        const auto predecessor = previous[state(mask, last)];
        mask ^= std::size_t{1} << (last / 2);
        last = predecessor;
    }
    route.back() = {&paths.back(), false};
}

/**
 * @brief Proposes a bounded route for longer windows using inexpensive nearest-neighbor costs.
 * @param paths Open strokes sharing a single feature role.
 * @param position Entry position in input coordinates.
 * @param printed Whether extrusion has already begun.
 * @param options Travel and retraction speeds.
 * @param route Destination array sized for every stroke.
 */
void SolveGreedy(
    std::span<const Toolpath> paths,
    glm::dvec2                position,
    bool                      printed,
    const GcodeOptions&       options,
    std::span<GcodePath>      route) {
    std::array<bool, kWindow> used{};
    for (std::size_t output = 0; output + 1 < paths.size(); ++output) {
        std::size_t best    = 0;
        bool        reverse = false;
        double      cost    = std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i + 1 < paths.size(); ++i) {
            if (used[i]) {
                continue;
            }
            for (const bool flip : {false, true}) {
                const double distance = glm::length(position - paths[i].points_[flip]);
                const bool   retract  = (printed || output != 0) && distance >= 2.0;
                const double candidate =
                    distance / options.travel_speed_ +
                    (retract ? 2.0 * options.retraction_ / options.retract_speed_ : 0.0);
                if (candidate < cost) {
                    best    = i;
                    reverse = flip;
                    cost    = candidate;
                }
            }
        }
        used[best]    = true;
        route[output] = {&paths[best], reverse};
        position      = paths[best].points_[!reverse];
    }
    route.back() = {&paths.back(), false};
}

/**
 * @brief Finds the cheapest two-endpoint traversal of a given stroke order, preserving its exit.
 * @param route Ordered strokes; orientation is updated in place.
 * @param entry Entry XY in model coordinates.
 * @param cost Exact transition cost, including the exporter's retraction rules.
 * @return Minimum commanded travel and retraction time for this order.
 */
template <typename Cost>
double OrientStrokes(std::span<GcodePath> route, glm::dvec2 entry, const Cost& cost) {
    std::array<std::array<bool, 2>, kWindow> predecessor{};
    std::array<double, 2>                    totals{
        cost(entry, *route.front().first, false, true),
        cost(entry, *route.front().first, true, true)};
    for (std::size_t i = 1; i < route.size(); ++i) {
        const auto&           previous = *route[i - 1].first;
        const auto&           next     = *route[i].first;
        std::array<double, 2> best{};
        for (bool reverse : {false, true}) {
            const double forward = totals[0] + cost(previous.points_.back(), next, reverse, false);
            const double backward =
                totals[1] + cost(previous.points_.front(), next, reverse, false);
            predecessor[i][reverse] = backward < forward;
            best[reverse]           = std::min(forward, backward);
        }
        totals = best;
    }
    bool reverse = false;
    for (std::size_t i = route.size(); i-- > 0;) {
        route[i].second = reverse;
        reverse         = predecessor[i][reverse];
    }
    return totals[0];
}

/**
 * @brief Compares a proposed route against the original using the exporter retraction policy.
 * @param layer Model boundaries available to the retraction decision.
 * @param paths Strokes of one infill role.
 * @param position Entry position in input coordinates.
 * @param printed Whether extrusion has already begun.
 * @param previousSparse Whether the entry position was emitted by same-layer sparse infill.
 * @param options Motion settings.
 * @param route Destination route of borrowed paths.
 */
void AddFillRun(
    const Layer&              layer,
    std::span<const Toolpath> paths,
    glm::dvec2                position,
    bool                      printed,
    bool                      previousSparse,
    const GcodeOptions&       options,
    std::vector<GcodePath>&   route) {
    if (paths.size() == 1) {
        route.emplace_back(&paths.front(), false);
        return;
    }
    const bool sparse = paths.front().role_ == PathRole::SPARSE_FILL;
    const auto cost   = [&](glm::dvec2 from, const Toolpath& to, bool reverse, bool first) {
        const auto point   = to.points_[reverse];
        const bool retract = NeedsGcodeRetraction(
            layer,
            from,
            point,
            printed || !first,
            sparse && (!first || previousSparse),
            to.width_,
            options);
        return glm::length(point - from) / options.travel_speed_ +
               (retract ? 2.0 * options.retraction_ / options.retract_speed_ : 0.0);
    };

    std::array<GcodePath, kWindow> scratch{};
    std::span<GcodePath>           optimized(scratch.data(), paths.size());
    if (paths.size() <= kExact + 1) {
        SolveExact(paths, position, cost, optimized);
    } else {
        SolveGreedy(paths, position, printed, options, optimized);
        if (IsSupport(paths.front().role_)) {
            // Compare the spatial order against the natural sweep, both with optimal directions.
            const double                   greedyCost = OrientStrokes(optimized, position, cost);
            std::array<GcodePath, kWindow> sweep{};
            for (std::size_t i = 0; i < paths.size(); ++i) {
                sweep[i].first = &paths[i];
            }
            const auto original = std::span(sweep).first(paths.size());
            if (OrientStrokes(original, position, cost) + 1e-9 < greedyCost) {
                std::ranges::copy(original, optimized.begin());
            }
        }
    }

    double originalCost  = 0.0;
    double optimizedCost = 0.0;
    auto   originalAt    = position;
    auto   optimizedAt   = position;
    for (std::size_t i = 0; i < paths.size(); ++i) {
        originalCost += cost(originalAt, paths[i], false, i == 0);
        originalAt                  = paths[i].points_.back();
        const auto& [path, reverse] = optimized[i];
        optimizedCost += cost(optimizedAt, *path, reverse, i == 0);
        optimizedAt = path->points_[!reverse];
    }
    if (optimizedCost + 1e-9 < originalCost) {
        route.insert(route.end(), optimized.begin(), optimized.end());
    } else {
        for (const auto& path : paths) {
            route.emplace_back(&path, false);
        }
    }
}

}

/**
 * @brief Checks whether a travel requires extrusion retraction before it begins.
 * @param layer Existing model section.
 * @param from Departure point in model XY.
 * @param to Destination point in model XY.
 * @param printed Whether extrusion has started.
 * @param betweenSparse Whether both paths are same-layer sparse infill.
 * @param width Upcoming extrusion width.
 * @param options Travel and retraction settings.
 * @return True when the export must retract before moving.
 */
bool NeedsGcodeRetraction(
    const Layer&        layer,
    glm::dvec2          from,
    glm::dvec2          to,
    bool                printed,
    bool                betweenSparse,
    double              width,
    const GcodeOptions& options) {
    return printed && options.retraction_ > 0.0 && glm::length(to - from) >= 2.0 &&
           !(options.omit_enclosed_infill_retractions_ && betweenSparse &&
             HasEnclosedTravel(layer, from, to, width));
}

/**
 * @brief Groups support and model paths and compares optimized local infill travel.
 * @param layer Validated paths to emit.
 * @param position Nozzle datum in input XY.
 * @param printed Whether the job has emitted extrusion.
 * @param options Travel profile and feature toggle.
 * @return Layer deposition order with optional stroke reversal.
 */
std::vector<GcodePath>
PlanGcodePaths(const Layer& layer, glm::dvec2 position, bool printed, const GcodeOptions& options) {
    std::vector<GcodePath> order;
    order.reserve(layer.paths_.size());
    bool       previousSparse = false;
    const bool hasIroning     = std::ranges::any_of(
        layer.paths_, [](const Toolpath& path) { return path.role_ == PathRole::IRONING; });
    for (int pass = 0; pass < (hasIroning ? 3 : 2); ++pass) {
        for (std::size_t i = 0; i < layer.paths_.size();) {
            const auto& path = layer.paths_[i];
            ++i;
            const int phase = IsSupport(path.role_) ? 0 : path.role_ == PathRole::IRONING ? 2 : 1;
            if (phase != pass) {
                continue;
            }
            if (CanReorder(path, options)) {
                const auto first = i - 1;
                while (i < layer.paths_.size() && i - first < kWindow &&
                       layer.paths_[i].role_ == path.role_ &&
                       CanReorder(layer.paths_[i], options)) {
                    ++i;
                }
                AddFillRun(
                    layer,
                    std::span(layer.paths_).subspan(first, i - first),
                    position,
                    printed,
                    previousSparse,
                    options,
                    order);
            } else {
                order.emplace_back(&path, false);
            }

            // All accepted local permutations preserve the end of the original group.
            const auto& last = layer.paths_[i - 1];
            position         = last.closed_ ? last.points_.front() : last.points_.back();
            printed          = true;
            previousSparse   = last.role_ == PathRole::SPARSE_FILL;
        }
    }
    return order;
}

}
