/**
 * @file
 * @brief Sizes rectangular support beams and rasterizes their layer cross-sections.
 */

#include "support-route.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::PrinterSlicer::Detail {

namespace {

/**
 * @brief Returns the minimum stroke length along the base of a supported web.
 * @param route Candidate with its current number of bead lanes.
 * @return Core length in millimeters, excluding rounded extrusion ends.
 */
double BaseLength(const SupportRoute& route) noexcept {
    const double core = std::max(1.5, static_cast<double>(route.lanes_)) * route.pitch_;
    if (route.form_ == SupportForm::RIB) {
        return core + route.span_;
    }
    // A fan keeps a wider load-bearing root than the individual twigs of a fork.
    return route.form_ == SupportForm::FAN ? core + 0.25 * route.span_ : core;
}

}

/**
 * @brief Resolves the maximum bonded width allowed by the current support profile.
 * @param options Process limits and optional load profile.
 * @return Width limit in millimeters.
 */
double SupportRoute::MaximumThickness(const SliceOptions& options) const noexcept {
    return options.tree_mechanics_ ? 2.0 * options.tree_mechanics_->maximum_radius_mm_
                                   : 64.0 * pitch_;
}

/**
 * @brief Tests printable lane counts in increasing material order.
 * @param options Optional calibrated load case and process limits.
 * @param layers Ordered print intervals.
 * @return True after finding a passing number of bonded lanes.
 */
bool SupportRoute::Size(const SliceOptions& options, std::span<const Layer> layers) noexcept {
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
    const auto&  mechanics    = options.tree_mechanics_;
    const double maxThickness = MaximumThickness(options);
    for (lanes_ = 1; lanes_ <= 64; ++lanes_) {
        const double web = lanes_ * pitch_;
        if (web + options.line_width_ - pitch_ > maxThickness + 1e-9) {
            return false;
        }
        // A shared web must provide bonded lanes under the complete transverse contact span.
        if ((lanes_ - 1) * pitch_ + Width(layers[top_]) < transverse_span_) {
            continue;
        }
        const double a = BaseLength(*this) * cosine;
        const double b = web * cosine;
        if (!mechanics) {
            // Without measured properties use a geometric height-to-thickness limit.
            stability_margin_ = 20.0 * std::min(a, b) / length;
            if (stability_margin_ >= 1.0) {
                return true;
            }
            continue;
        }

        // Each branch must carry the full factored contact load on its weakest section.
        // Rectangular-beam stress includes eccentric loading about both principal axes.
        const double force       = contacts_ * mechanics->axial_load_per_tip_n_;
        const double side        = contacts_ * mechanics->lateral_load_per_tip_n_ * length;
        const auto   footOffset  = base_shift_ + head_offset_;
        const double crossOffset = std::max(
            std::abs(glm::dot(footOffset, Left(direction_))),
            std::abs(glm::dot(head_offset_, Left(direction_))));
        const double alongOffset = std::max(
            std::abs(glm::dot(footOffset, direction_)),
            std::abs(glm::dot(head_offset_, direction_)));
        const double mx        = side + force * (0.5 * transverse_span_ + crossOffset);
        const double my        = side + force * (0.5 * span_ + alongOffset);
        const double stress    = (force + 6.0 * (mx / b + my / a)) / (a * b);
        const double inertia   = a * b * std::min(a * a, b * b) / 12.0;
        const double effective = length * mechanics->effective_length_factor_;
        // Using the minimum rigidity over the entire load path also bounds a tapered fork.
        const double critical = std::numbers::pi * std::numbers::pi * mechanics->modulus_mpa_ *
                                inertia / (effective * effective);
        const double stressMargin =
            mechanics->allowable_stress_mpa_ / (stress * mechanics->safety_factor_);
        const double bucklingMargin = force > 0.0 ? critical / (force * mechanics->safety_factor_)
                                                  : std::numeric_limits<double>::infinity();
        stability_margin_           = std::min(stressMargin, bucklingMargin);
        if (stability_margin_ >= 1.0) {
            return true;
        }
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
        const double length    = std::max(BaseLength(*this), topLength - 2.0 * travel);
        sections[0]            = make(-0.5 * length, 0.5 * length);
        return 1;
    }

    // Union touching bead ends before emitting a fork junction, so the joint
    // stays solid and the shared trunk is extruded once on each lane.
    std::size_t count = 0;
    for (std::size_t i = 0; i < contacts_; ++i) {
        const double tip    = span_ * (static_cast<double>(i) / (contacts_ - 1) - 0.5);
        const double offset = std::copysign(std::max(0.0, std::abs(tip) - travel), tip);
        const auto   next   = make(offset - 0.5 * core, offset + 0.5 * core);
        if (count && glm::dot(next.a_ - sections[count - 1].b_, direction_) <= width) {
            sections[count - 1].b_ = next.b_;
        } else {
            sections[count++] = next;
        }
    }
    return count;
}

}
