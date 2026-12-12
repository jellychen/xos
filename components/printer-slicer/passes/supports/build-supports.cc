/**
 * @file
 * @brief Generates constant-direction support ribs by descending scanline projection.
 */

#include "build-supports.h"
#include "auto-supports.h"
#include "tree-supports.h"

#include "../../geometry/scan-line.h"

#include <cmath>
#include <cstdint>
#include <numbers>

namespace XOS::PrinterSlicer::Detail {

namespace {

/**
 * @brief Merges two ordered interval lists into a normalized union.
 * @param a First interval list.
 * @param b Second interval list.
 * @return The union of both operands.
 */
Intervals Union(const Intervals& a, const Intervals& b) {
    Intervals   out;
    std::size_t i = 0;
    std::size_t j = 0;
    while (i != a.size() || j != b.size()) {
        const auto range = j == b.size() || (i != a.size() && a[i].x < b[j].x) ? a[i++] : b[j++];
        if (!out.empty() && range.x <= out.back().y) {
            out.back().y = std::max(out.back().y, range.y);
        } else {
            out.push_back(range);
        }
    }
    return out;
}

/**
 * @brief Expands a raw section along a support row by an actual planar distance.
 * @param section Layer edge index.
 * @param occupied Raw model intervals on the row.
 * @param start Row datum in local XY.
 * @param direction Unit direction of the support row.
 * @param domain Horizontal support domain.
 * @param radius Model expansion distance.
 * @return Occupied intervals including the requested clearance.
 */
Intervals Expand(
    const EdgeIndex& section,
    const Intervals& occupied,
    glm::dvec2       start,
    glm::dvec2       direction,
    glm::dvec2       domain,
    double           radius) {
    return Union(occupied, ScanCapsules(section, start, direction, domain, radius));
}

/**
 * @brief Builds support ribs with model clearances and skips rows without overhang demand.
 * @param alongX Whether ribs run along X rather than Y.
 * @param alternate Whether to emit only on layers of matching parity.
 * @param sections Layer geometry ordered by Z.
 * @param origin Offset to original XY.
 * @param options Support process controls.
 * @param stop Cooperative cancellation.
 * @param layers Destination for appended support paths.
 * @return Failure or NONE.
 */
SliceError BuildRibs(
    bool                       alongX,
    bool                       alternate,
    std::span<const EdgeIndex> sections,
    glm::dvec2                 origin,
    const SliceOptions&        options,
    StopToken                  stop,
    std::vector<Layer>&        layers) {
    if (layers.size() < 2 || options.support_density_ == 0.0) {
        return {};
    }
    glm::dvec2 low(std::numeric_limits<double>::infinity());
    glm::dvec2 high(-std::numeric_limits<double>::infinity());
    for (const auto& section : sections) {
        if (!section.edges_.empty()) {
            low  = glm::min(low, section.boxes_[1][0]);
            high = glm::max(high, section.boxes_[1][1]);
        }
    }
    if (low.y >= high.y) {
        return {};
    }

    const double pitch =
        options.line_width_ *
        (options.support_interface_layers_ > 0 ? 0.9 : 1.0 / options.support_density_);
    const int  across = alongX ? 1 : 0;
    const int  along  = 1 - across;
    const auto first  = static_cast<std::int64_t>(std::ceil(low[across] / pitch - 0.5));
    const auto last   = static_cast<std::int64_t>(std::floor(high[across] / pitch - 0.5));
    const auto rows   = std::max<std::int64_t>(0, last - first + 1);
    if (rows > static_cast<std::int64_t>(options.max_paths_per_layer_) * 16 ||
        static_cast<std::uint64_t>(rows) * layers.size() > 25000000u) {
        return {ErrorCode::RESOURCE_LIMIT, "Support scan budget exceeded."};
    }

    const double     gradient  = 1.0 / std::tan(options.support_angle_ * std::numbers::pi / 180.0);
    const double     clearance = options.support_xy_gap_ + options.line_width_ * 0.5;
    const glm::dvec2 domain{low[along], high[along]};
    const glm::dvec2 direction = alongX ? glm::dvec2(1.0, 0.0) : glm::dvec2(0.0, 1.0);

    // Precompute which lower layer can first carry support for each potential overhang.
    std::vector<std::size_t> roots(layers.size(), layers.size());
    std::size_t              root = 0;
    for (std::size_t i = 1; i < layers.size(); ++i) {
        const double limit = layers[i].bottom_z_ - options.support_z_gap_ + 1e-9;
        while (root + 1 < i && layers[root + 1].top_z_ <= limit) {
            ++root;
        }
        if (layers[root].top_z_ <= limit) {
            roots[i] = root;
        }
    }

    std::vector<Intervals> occupied(layers.size());
    std::vector<Intervals> demand(layers.size());
    std::vector<Intervals> blocked(layers.size());
    std::vector<Intervals> inaccessible(layers.size());
    for (auto row = first; row <= last; ++row) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while projecting supports."};
        }
        const double phase = static_cast<double>(row);
        glm::dvec2   start(0.0);
        start[across] = (phase + 0.5) * pitch;
        for (std::size_t i = 0; i < layers.size(); ++i) {
            occupied[i] = ScanInside(sections[i], start, direction);
            demand[i].clear();
            blocked[i].clear();
            inaccessible[i].clear();
        }

        bool hasDemand = false;
        for (std::size_t i = 1; i < layers.size(); ++i) {
            if (roots[i] == layers.size() || occupied[i].empty()) {
                continue;
            }
            const double lateral = (layers[i].sample_z_ - layers[i - 1].sample_z_) * gradient;
            const auto   covered =
                Expand(sections[i - 1], occupied[i - 1], start, direction, domain, lateral);
            const auto overhang = Subtract(occupied[i], covered);
            if (!overhang.empty()) {
                demand[roots[i]] = Union(demand[roots[i]], overhang);
                hasDemand        = true;
            }
        }
        if (!hasDemand) {
            continue;
        }

        for (std::size_t i = 0; i < layers.size(); ++i) {
            blocked[i] = Expand(sections[i], occupied[i], start, direction, domain, clearance);
            if (options.support_placement_ == SupportPlacement::BUILD_PLATE && i > 0) {
                inaccessible[i] = Union(inaccessible[i - 1], blocked[i - 1]);
            }
        }

        const double density =
            options.support_interface_layers_ == 0 ? 1.0 : options.support_density_;
        const bool emitBulk = std::floor((phase + 1.0) * density) > std::floor(phase * density);
        Intervals  carry;
        std::vector<Intervals> interface(options.support_interface_layers_);
        for (std::size_t i = layers.size(); i-- > 0;) {
            if (!interface.empty()) {
                interface[i % interface.size()] = demand[i];
            }
            auto desired = Union(carry, demand[i]);
            if (desired.empty()) {
                continue;
            }
            carry = Subtract(Subtract(desired, blocked[i]), inaccessible[i]);
            Intervals dense;
            if (!interface.empty()) {
                for (const auto& section : interface) {
                    dense = Union(dense, section);
                }
                dense = Intersect(dense, carry);
            }
            if (alternate && ((i % 2 == 0) != alongX)) {
                continue;
            }

            const auto bulk = emitBulk ? Subtract(carry, dense) : Intervals{};
            const auto emit = [&](const Intervals& spans, PathRole role) {
                for (const auto span : spans) {
                    if (span.y - span.x <= options.line_width_) {
                        continue;
                    }
                    auto& paths = layers[i].paths_;
                    if (paths.size() >= options.max_paths_per_layer_) {
                        return false;
                    }
                    const double radius = options.line_width_ * 0.5;
                    paths.push_back({
                        {start + origin + direction * (span.x + radius),
                         start + origin + direction * (span.y - radius)},
                        role,
                        options.line_width_,
                        false
                    });
                    paths.back().support_form_ = alternate ? SupportForm::GRID : SupportForm::RIB;
                }
                return true;
            };
            if (!emit(dense, PathRole::SUPPORT_INTERFACE) || !emit(bulk, PathRole::SUPPORT)) {
                return {ErrorCode::RESOURCE_LIMIT, "Support path limit exceeded.", i};
            }
        }
    }
    return {};
}

}

/**
 * @brief Dispatches support generation according to the selected pattern.
 * @param sections Layer boundaries in print order.
 * @param origin Translation to original coordinates.
 * @param options Support settings.
 * @param stop Cooperative cancellation.
 * @param layers Path destination.
 * @param timing Machine settings for checking the full and tapered alternatives.
 * @param tips Elevated point minima and hanging ridge samples from the original welded mesh, in
 * local coordinates.
 * @return Failure or NONE.
 */
SliceError BuildSupports(
    std::span<const EdgeIndex>  sections,
    glm::dvec2                  origin,
    const SliceOptions&         options,
    StopToken                   stop,
    std::vector<Layer>&         layers,
    std::span<const glm::dvec3> tips,
    const SupportTiming&        timing) {
    if (options.support_pattern_ == SupportPattern::AUTO) {
        return BuildAutoSupports(sections, origin, options, stop, layers, tips, timing);
    }
    if (options.support_pattern_ == SupportPattern::TREE) {
        return BuildTreeSupports(sections, origin, options, stop, layers);
    }
    const bool grid  = options.support_pattern_ == SupportPattern::GRID;
    const auto first = BuildRibs(true, grid, sections, origin, options, stop, layers);
    if (first.code_ != ErrorCode::NONE || !grid) {
        return first;
    }
    return BuildRibs(false, true, sections, origin, options, stop, layers);
}
}
