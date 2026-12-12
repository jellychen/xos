/**
 * @file
 * @brief Solves buckling and elastic displacement along each rooted tree of hollow supports.
 */

#include "tree-load-path.h"

#include "tree-section-load.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <utility>

#include <glm/geometric.hpp>

namespace XOS::PrinterSlicer::Detail {

namespace {

/**
 * @brief One section of a rooted tree in parent-before-child order, valid for one solve.
 */
struct LoadedSection {
    /**
     * @brief Routed tube receiving the solved radius, its layer and its parent within the root.
     */
    SupportBranch* branch_;
    std::size_t    layer_, parent_;
    /**
     * @brief Centerline length, horizontal drift, and deposition height in mm.
     */
    double length_, drift_, height_;
    /**
     * @brief Carried contact count and maximum eccentricity at the upper end, in mm.
     */
    std::size_t tips_;
    double      eccentricity_;
    /**
     * @brief Longest remaining path and sum of all remaining contact paths above this section.
     */
    double reach_ = 0.0, reach_sum_ = 0.0;
    /**
     * @brief Lower and upper outer radii from strength, machine and geometry constraints.
     */
    double floor_ = 0.0, limit_ = 0.0;
    /**
     * @brief Integrated buckling demand divided by pi times bead width.
     */
    double buckling_ = 0.0;
    /**
     * @brief Factored moment integrals divided by E. Dividing by I yields radians and mm.
     */
    double rotation_load_ = 0.0, displacement_load_ = 0.0;
    /**
     * @brief Section weight for the current single-parameter taper search.
     */
    double weight_ = 0.0;
    /**
     * @brief Trial rotation and deflection at this section's top, in radians and mm.
     */
    double angle_ = 0.0, displacement_ = 0.0;

    /**
     * @brief Limits radius changes so adjacent beads retain at least 15 percent overlap.
     * @param width Nominal bead width in mm.
     * @return Available radial change after lateral drift, negative if walls cannot meet.
     */
    [[nodiscard]] double AllowedChange(double width) const noexcept {
        return 0.85 * width - drift_;
    }
};

/**
 * @brief Integrates force and moment contributions while transferring tip loads toward the root.
 * @param sections One bed-connected tree ordered from bottom to top.
 * @param mechanics Applied loads, material properties and design limits.
 * @param width Printed tube wall thickness in millimeters.
 * @param stop Cooperative cancellation token.
 * @return NONE or the layer where strength or geometry first prevents a solution.
 */
SliceError AssembleLoads(
    std::span<LoadedSection> sections,
    const SupportMechanics&  mechanics,
    double                   width,
    StopToken                stop) {
    const double compliance     = mechanics.safety_factor_ / mechanics.modulus_mpa_;
    const double effective      = mechanics.effective_length_factor_ * 0.5;
    const double bucklingFactor = mechanics.axial_load_per_tip_n_ * compliance *
                                  std::max(1.0, effective * effective) / (std::numbers::pi * width);

    for (std::size_t i = sections.size(); i-- > 0;) {
        auto& section = sections[i];
        if (stop.stop_requested()) {
            return {
                ErrorCode::CANCELLED, "Cancelled while assembling branch loads.", section.layer_};
        }
        const double length      = section.length_;
        const double arm         = section.reach_ + length;
        const double offset      = section.eccentricity_ + section.drift_;
        auto         local       = mechanics;
        local.maximum_radius_mm_ = section.limit_;
        const auto radius        = RequiredTreeRadius(local, width, arm, offset, section.tips_);
        if (!radius) {
            return {
                ErrorCode::SUPPORT_STABILITY_FAILED,
                "Tree section cannot carry the load within its available radius.",
                section.layer_};
        }
        section.floor_ = *radius;

        /*
         * For each tip, Cauchy-Schwarz bounds the destabilizing work using its
         * remaining arc length. Use I >= pi * width * centerlineRadius^3.
         */
        const double count = static_cast<double>(section.tips_);
        section.buckling_  = bucklingFactor * length * (section.reach_sum_ + 0.5 * count * length);

        if (mechanics.maximum_tip_deflection_mm_) {
            /*
             * Bound the moment at the upper end by the sum of lateral lever arms and
             * the greatest axial eccentricity. Both grow linearly toward the lower end.
             * Integrate M/E and its first moment exactly over this constant section.
             */
            const double axial     = mechanics.axial_load_per_tip_n_ * count;
            const double lateral   = mechanics.lateral_load_per_tip_n_;
            const double topMoment = lateral * section.reach_sum_ + axial * section.eccentricity_;
            const double increase  = lateral * count * length + axial * section.drift_;
            section.rotation_load_ = compliance * length * (topMoment + increase * 0.5);
            section.displacement_load_ =
                compliance * length * length * (topMoment * 0.5 + increase / 3.0);
        }
        if (i > 0) {
            auto&        parent = sections[section.parent_];
            const double change = section.AllowedChange(width);
            if (change < 0.0) {
                return {
                    ErrorCode::SUPPORT_STABILITY_FAILED,
                    "Consecutive calibrated tree walls cannot overlap.",
                    section.layer_};
            }
            parent.limit_ = std::min(parent.limit_, section.limit_ + change);
            parent.tips_ += section.tips_;
            parent.reach_ = std::max(parent.reach_, arm);
            parent.reach_sum_ += section.reach_sum_ + count * length;
            parent.eccentricity_ = std::max(parent.eccentricity_, offset);
        }
    }

    /*
     * Descendant caps have reached the root. A forward pass propagates constraints
     * from ancestors and siblings, leaving the largest printable radius at each node.
     */
    for (auto& section : sections.subspan(1)) {
        const auto& parent = sections[section.parent_];
        section.limit_     = std::min(section.limit_, parent.limit_ + section.AllowedChange(width));
        if (section.floor_ > section.limit_) {
            return {
                ErrorCode::SUPPORT_STABILITY_FAILED,
                "Tree wall cannot maintain overlap within the available clearance.",
                section.layer_};
        }
    }
    return {};
}

/**
 * @brief Applies one monotone taper scale to the current allowable interval.
 * @param section Tube and load-specific weight.
 * @param scale Common scale across this root. Infinity selects all available reinforcement.
 * @param halfWidth Centerline to bead exterior distance in mm.
 * @return Trial outer radius, including the wall.
 */
double TrialRadius(const LoadedSection& section, double scale, double halfWidth) noexcept {
    if (section.weight_ == 0.0) {
        return section.floor_;
    }
    return std::clamp(halfWidth + scale * section.weight_, section.floor_, section.limit_);
}

/**
 * @brief Finds the smallest passing reinforcement scale on one rooted support.
 * @param sections Connected sections in parent-before-child order.
 * @param width Nominal wall thickness in mm.
 * @param deflection Empty for the whole-tree buckling pass, otherwise the tip limit in mm.
 * @param stop Cooperative cancellation token.
 * @return NONE or the failure of a fully reinforced tree.
 */
SliceError Reinforce(
    std::span<LoadedSection> sections,
    double                   width,
    std::optional<double>    deflection,
    StopToken                stop) {
    const double halfWidth    = 0.5 * width;
    const double inertiaScale = std::numbers::pi * width;
    const double limit        = deflection.value_or(1.0);

    /*
     * At a fork, both children inherit the parent's displacement and rotation.
     * The bending moments above are unsigned bounds, so the maximum over all
     * section ends also covers intermediate contacts and unequal-height tips.
     */
    const auto passes = [&](double scale) {
        double utilization = 0.0;
        for (auto& section : sections) {
            const double center = TrialRadius(section, scale, halfWidth) - halfWidth;
            if (!deflection) {
                utilization += section.buckling_ / (center * center * center);
                if (!(utilization <= limit)) {
                    return false;
                }
                continue;
            }
            const double inertia =
                inertiaScale * center * (center * center + halfWidth * halfWidth);
            const auto&  parent = sections[section.parent_];
            const double angle  = section.layer_ ? parent.angle_ : 0.0;
            const double shift  = section.layer_ ? parent.displacement_ : 0.0;
            section.angle_      = angle + section.rotation_load_ / inertia;
            section.displacement_ =
                shift + angle * section.length_ + section.displacement_load_ / inertia;
            if (!(section.displacement_ <= limit)) {
                return false;
            }
        }
        return true;
    };

    if (passes(0.0)) {
        return {};
    }

    /*
     * Material per layer scales with centerline radius. Minimizing its sum
     * under a weighted inverse-cube compliance bound gives fourth-root weights.
     * The displacement pass tests the exact hollow-section inertia at every trial.
     */
    double high = std::numeric_limits<double>::infinity();
    for (auto& section : sections) {
        const double demand =
            deflection ? section.rotation_load_ * section.reach_ + section.displacement_load_
                       : section.buckling_;
        section.weight_ = std::sqrt(std::sqrt(demand / section.height_));
        if (section.weight_ > 0.0) {
            high = std::min(high, (section.limit_ - halfWidth) / section.weight_);
        }
    }
    if (!(high > 0.0 && std::isfinite(high)) || !passes(std::numeric_limits<double>::infinity())) {
        return {
            ErrorCode::SUPPORT_STABILITY_FAILED,
            deflection ? "Tree exceeds the tip displacement limit at maximum reinforcement."
                       : "Tree exceeds the buckling limit at maximum reinforcement.",
            sections.front().layer_};
    }

    /*
     * Start when the first section saturates at its local limit. Extend the
     * bracket when reinforcement must move to other sections with spare room.
     */
    double low = 0.0;
    while (!passes(high)) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while bracketing tree reinforcement."};
        }
        low = high;
        high *= 2.0;
    }
    for (int step = 0; step < 24; ++step) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while sizing the tree taper."};
        }
        const double mid = std::midpoint(low, high);
        if (passes(mid)) {
            high = mid;
        } else {
            low = mid;
        }
    }
    for (auto& section : sections) {
        section.floor_ = TrialRadius(section, high, halfWidth);
    }
    return {};
}

/**
 * @brief Identifies mechanically identical roots within one layer schedule and calibration.
 * @param solved Already solved root, whose accumulated loads and limits have been modified.
 * @param next Unsolved root ordered by layer and local parent index.
 * @return True when every input to the scalar beam calculation agrees exactly.
 */
[[nodiscard]] bool SameLoadCase(
    std::span<const LoadedSection> solved,
    std::span<const LoadedSection> next) noexcept {
    /*
     * The routed branches retain the original samples and clearance limits. Layer
     * identity fixes height, and the conservative force model uses drift magnitude
     * only. No approximate matching across radii, loads or parent links is safe.
     */
    return std::ranges::equal(solved, next, [](const LoadedSection& a, const LoadedSection& b) {
        return a.layer_ == b.layer_ && a.parent_ == b.parent_ && a.drift_ == b.drift_ &&
               a.branch_->tip_count_ == b.branch_->tip_count_ &&
               a.branch_->tip_offset_ == b.branch_->tip_offset_ &&
               a.branch_->radius_limit_ == b.branch_->radius_limit_;
    });
}

}

/**
 * @brief Sizes every independently rooted support under its actual set of contact loads.
 * @param layers Bed-relative deposition intervals.
 * @param mechanics Calibrated material and loading profile.
 * @param width Extruded tube wall thickness.
 * @param stop Cooperative cancellation token.
 * @param tree Parent-linked sections with sampled tip loads and local geometric radius limits.
 * @return NONE or a structured stability or cancellation failure.
 */
SliceError SizeLoadedTree(
    std::span<const Layer>                   layers,
    const SupportMechanics&                  mechanics,
    double                                   width,
    StopToken                                stop,
    std::vector<std::vector<SupportBranch>>& tree) {
    if (tree.empty() || tree.size() != layers.size()) {
        return {ErrorCode::INVALID_OPTIONS, "Expected one tree level per deposition layer."};
    }

    /*
     * Build compact per-root arrays so a constrained stem never forces search
     * iterations or extra material on unrelated stems. Links are local indices.
     */
    std::vector<std::vector<LoadedSection>> roots(tree.front().size());
    using Link = std::pair<std::size_t, std::size_t>;
    std::vector<Link> previous, current;
    for (std::size_t i = 0; i < tree.size(); ++i) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while grouping branch loads.", i};
        }
        current.resize(tree[i].size());
        const double height = layers[i].top_z_ - layers[i].bottom_z_;
        for (std::size_t j = 0; j < tree[i].size(); ++j) {
            auto& branch = tree[i][j];
            if (!branch.anchored_) {
                if (branch.tip_count_) {
                    return {
                        ErrorCode::SUPPORT_STABILITY_FAILED,
                        "A loaded branch does not reach the bed.",
                        i};
                }
                continue;
            }
            const auto parent = branch.parent_;
            if (i && (parent >= previous.size() || !tree[i - 1][parent].anchored_)) {
                return {ErrorCode::SUPPORT_STABILITY_FAILED, "Missing lower branch attachment.", i};
            }
            const auto [root, index] = i ? previous[parent] : Link{j, 0};
            auto& sections           = roots[root];
            current[j]               = {root, sections.size()};
            const double drift =
                i ? glm::length(branch.center_ - tree[i - 1][parent].center_) : 0.0;
            const double length = drift > 0.0 ? std::hypot(height, drift) : height;
            sections.push_back(
                {&branch, i, index, length, drift, height, branch.tip_count_, branch.tip_offset_});
            sections.back().limit_ = std::min(branch.radius_limit_, mechanics.maximum_radius_mm_);
        }
        previous.swap(current);
    }

    /*
     * Regular sampling frequently produces entire rows of identical tubes. Reuse
     * the last matching profile within this solve, without a global cache or any
     * shared state between concurrent slices.
     */
    std::span<const LoadedSection> previousRoot;
    for (auto& sections : roots) {
        if (sections.empty()) {
            continue;
        }
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while sizing tree roots."};
        }
        if (SameLoadCase(previousRoot, sections)) {
            for (std::size_t i = 0; i < sections.size(); ++i) {
                sections[i].floor_ = previousRoot[i].floor_;
            }
            continue;
        }
        auto status = AssembleLoads(sections, mechanics, width, stop);
        if (status.code_ == ErrorCode::NONE && mechanics.axial_load_per_tip_n_ > 0.0) {
            status = Reinforce(sections, width, std::nullopt, stop);
        }
        if (status.code_ == ErrorCode::NONE && mechanics.maximum_tip_deflection_mm_) {
            status = Reinforce(sections, width, mechanics.maximum_tip_deflection_mm_, stop);
        }
        if (status.code_ != ErrorCode::NONE) {
            return status;
        }

        /*
         * Apply the smallest increases needed for wall overlap. Propagated caps
         * guarantee room for each increase. Larger radii only reduce utilization.
         */
        for (std::size_t i = sections.size(); --i > 0;) {
            const auto& child  = sections[i];
            auto&       parent = sections[child.parent_];
            parent.floor_      = std::max(parent.floor_, child.floor_ - child.AllowedChange(width));
        }
        for (auto& child : std::span(sections).subspan(1)) {
            const auto& parent = sections[child.parent_];
            child.floor_       = std::max(child.floor_, parent.floor_ - child.AllowedChange(width));
        }
        previousRoot = sections;
    }
    if (stop.stop_requested()) {
        return {ErrorCode::CANCELLED, "Cancelled before publishing tree radii."};
    }
    for (const auto& sections : roots) {
        for (const auto& section : sections) {
            section.branch_->radius_ = section.floor_;
        }
    }
    return {};
}

}
