/**
 * @file
 * @brief Sizes rectangular support beams and rasterizes their layer cross-sections.
 */

#include "support-route.h"

#include "../../physics/web-section-load.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::PrinterSlicer::Detail {

namespace {

/**
 * @brief Returns the longitudinal material reserved by the selected support form.
 * @param route Candidate with its current number of bead lanes.
 * @return Length added to the printable core in millimeters.
 */
double BaseExtension(const SupportRoute& route) noexcept {
    if (route.form_ == SupportForm::RIB) {
        return route.span_;
    }
    // A fan keeps a wider load-bearing root than the individual twigs of a fork.
    return route.form_ == SupportForm::FAN ? 0.25 * route.span_ : 0.0;
}
}

/**
 * @brief Resolves the maximum bonded width allowed by the current support profile.
 * @param options Process limits and optional load profile.
 * @return Width limit in millimeters.
 */
double SupportRoute::MaximumThickness(const SliceOptions& options) const noexcept {
    const auto* mechanics = options.ActiveSupportMechanics();
    return mechanics ? 2.0 * mechanics->maximum_radius_mm_ : 64.0 * pitch_;
}

/**
 * @brief Tests printable lane counts in increasing material order.
 * @param options Optional calibrated load case and process limits.
 * @param layers Ordered print intervals.
 * @param taperSelected Explicitly compute a compact alternate for an accepted route.
 * @return True after finding a passing number of bonded lanes.
 */
bool SupportRoute::Size(
    const SliceOptions&    options,
    std::span<const Layer> layers,
    bool                   taperSelected) noexcept {
    const double height    = layers[top_].top_z_ - layers[bottom_].bottom_z_;
    const double available = layers[top_].top_z_ - layers[bottom_].top_z_;
    const double shift     = glm::length(base_shift_);
    if (shift > slope_ * available + 1e-9) {
        return false;
    }

    // Bound the length and projected section of the most inclined load path.
    double lean = available > 0.0 ? shift / available : 0.0;
    if (contacts_ > 1 && (form_ == SupportForm::TREE || form_ == SupportForm::FAN)) {
        lean = std::max(lean, slope_);
    }
    const double cosine       = 1.0 / std::hypot(1.0, lean);
    const double length       = height / cosine;
    const auto*    mechanics    = options.ActiveSupportMechanics();
    const double maxThickness = MaximumThickness(options);
    const double   extension    = BaseExtension(*this);
    WebSectionLoad load;
    if (mechanics) {
        const auto foot         = base_shift_ + head_offset_;
        const auto eccentricity = [&](glm::dvec2 axis, double span) {
            return 0.5 * span +
                   std::max(std::abs(glm::dot(foot, axis)), std::abs(glm::dot(head_offset_, axis)));
        };
        load = WebSectionLoad::FromContacts(
            *mechanics,
            contacts_,
            length,
            eccentricity(direction_, span_),
            eccentricity(Left(direction_), transverse_span_));
    }
    for (lanes_ = 1; lanes_ <= 64; ++lanes_) {
        const double web = lanes_ * pitch_;
        if (web + options.line_width_ - pitch_ > maxThickness + 1e-9) {
            return false;
        }
        // A shared web must provide bonded lanes under the complete transverse contact span.
        if ((lanes_ - 1) * pitch_ + Width(layers[top_]) < transverse_span_) {
            continue;
        }
        core_length_            = std::max(1.5, static_cast<double>(lanes_)) * pitch_;
        const double fullLength = core_length_;
        const double a          = (core_length_ + extension) * cosine;
        const double b = web * cosine;
        if (!mechanics) {
            // Without measured properties use a geometric height-to-thickness limit.
            stability_margin_ = 20.0 * std::min(a, b) / length;
            if (stability_margin_ >= 1.0) {
                return true;
            }
            continue;
        }

        stability_margin_ = load.Margin(a, b);
        if (!(stability_margin_ >= 1.0)) {
            continue;
        }
        if (taperSelected || mechanics->web_sizing_ == SupportWebSizing::MINIMUM_MATERIAL) {
            const double requiredLength = load.MinimumLength(b);
            core_length_                = std::clamp(
                requiredLength / cosine - extension + 1e-10,
                std::min(options.line_width_, fullLength),
                fullLength);
            const double compactMargin = load.Margin((core_length_ + extension) * cosine, b);
            if (compactMargin >= 1.0) {
                stability_margin_ = compactMargin;
            } else {
                core_length_ = fullLength;
            }
        }
        return true;
    }
    return false;
}

/**
 * @brief Recovers the extrusion width for a prescribed effective road spacing.
 * @param layer Deposition interval.
 * @return Stadium-bead width matching the G-code volume calculation.
 */
double SupportRoute::Width(const Layer& layer) const noexcept {
    return pitch_ + (layer.top_z_ - layer.bottom_z_) * (1.0 - std::numbers::pi / 4.0);
}

/**
 * @brief Resolves an individual deposited lane for clearance, support, and output.
 * @param section Center envelope at the deposition plane.
 * @param lane Zero-based bonded lane index.
 * @param width Actual deposition width.
 * @return Local swept segment with its actual radius.
 */
SupportFootprint SupportRoute::Bead(const SupportFootprint& section, std::size_t lane, double width)
    const noexcept {
    const auto offset = Left(direction_) * ((lane - 0.5 * (lanes_ - 1)) * pitch_);
    return {section.a_ + offset, section.b_ + offset, width * 0.5};
}

/**
 * @brief Forms the union of converging twig intervals or a single continuous web.
 * @param layers Print schedule.
 * @param index Current layer inside the route.
 * @param sections Output center strokes and enclosing capsules in local XY.
 * @return Number of disjoint strokes before replication across bead lanes.
 */
std::size_t SupportRoute::Sections(
    std::span<const Layer>                      layers,
    std::size_t                                 index,
    std::array<SupportFootprint, kMaxForkTips>& sections) const noexcept {
    const double z          = layers[index].top_z_;
    const double fullHeight = layers[top_].top_z_ - layers[bottom_].top_z_;
    const double t          = fullHeight > 0.0 ? (layers[top_].top_z_ - z) / fullHeight : 0.0;
    // Inclining the entire web and spreading its tips share one per-layer overlap budget.
    const double drift  = fullHeight > 0.0 ? glm::length(base_shift_) / fullHeight : 0.0;
    const double travel = std::max(0.0, slope_ - drift) * std::max(0.0, interface_z_ - z);
    const auto   center = center_ + base_shift_ * t;
    const double width  = Width(layers[index]);
    const double radius = 0.5 * (width + (lanes_ - 1) * pitch_);
    const auto   make   = [&](double left, double right) {
        return SupportFootprint{center + direction_ * left, center + direction_ * right, radius};
    };
    const double core = std::max(1.5, static_cast<double>(lanes_)) * pitch_;
    if (form_ != SupportForm::TREE || contacts_ == 1) {
        const double topLength = core + span_;
        const double length =
            std::max(core_length_ + BaseExtension(*this), topLength - 2.0 * travel);
        sections[0]            = make(-0.5 * length, 0.5 * length);
        return 1;
    }

    // Union touching bead ends before emitting a fork junction, so the joint
    // stays solid and the shared trunk is extruded once on each lane.
    // Twig translation spends the overlap allowance first. Narrow the trunk only after convergence.
    const double trunk = std::max(core_length_, core - 2.0 * std::max(0.0, travel - 0.5 * span_));
    std::size_t count = 0;
    for (std::size_t i = 0; i < contacts_; ++i) {
        const double tip    = span_ * (static_cast<double>(i) / (contacts_ - 1) - 0.5);
        const double offset = std::copysign(std::max(0.0, std::abs(tip) - travel), tip);
        const auto   next   = make(offset - 0.5 * trunk, offset + 0.5 * trunk);
        if (count && glm::dot(next.a_ - sections[count - 1].b_, direction_) <= width) {
            sections[count - 1].b_ = next.b_;
        } else {
            sections[count++] = next;
        }
    }
    return count;
}

}
