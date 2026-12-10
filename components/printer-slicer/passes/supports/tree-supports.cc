/**
 * @file
 * @brief Routes obstacle-checked branches from sampled overhangs to the build plate.
 */

#include "tree-supports.h"

#include "../../geometry/scan-line.h"
#include "tree-section-load.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <numeric>

namespace XOS::PrinterSlicer::Detail {

namespace {

/**
 * @brief Sentinel for a branch with no downward continuation.
 */
constexpr std::size_t kUnconnected = std::numeric_limits<std::size_t>::max();

/**
 * @brief Per-level branching bound for the local neighborhood search.
 */
constexpr std::size_t kMaxBranches = 1024;

/**
 * @brief Models one circular cross-section and its route to the supporting layer below.
 */
struct Branch {
    /**
     * @brief Center of a branch in local XY coordinates.
     */
    glm::dvec2 center_;
    /**
     * @brief Radius to the outside of the supporting bead.
     */
    double radius_;
    /**
     * @brief Index into the next lower support layer, or the disconnected sentinel.
     */
    std::size_t parent_ = kUnconnected;
    /**
     * @brief Number of sampled contacts whose loads pass through this section.
     */
    std::size_t tip_count_ = 0;
    /**
     * @brief Z height of the highest supported contact in millimeters.
     */
    double highest_tip_z_ = 0.0;
    /**
     * @brief Sum of the supported contacts' heights for the whole-tree buckling estimate.
     */
    double contact_height_sum_ = 0.0;
    /**
     * @brief Upper bound on the eccentricity of the loads received at this branch.
     */
    double tip_offset_ = 0.0;
    /**
     * @brief Geometric factor for distributing required bending inertia across the rooted tree.
     */
    double buckling_weight_ = 0.0;
    /**
     * @brief Index in the bed layer through which the branch transfers its load.
     */
    std::size_t root_ = 0;
    /**
     * @brief Set after the lower attachment has been verified.
     */
    bool anchored_ = false;
};

/**
 * @brief Tests whether a circular branch section clears solid material and all edges.
 * @param section Model boundary index.
 * @param center Local disk center.
 * @param radius Radius including the requested XY gap.
 * @return True if the expanded footprint lies outside the model.
 */
bool Clears(const EdgeIndex& section, glm::dvec2 center, double radius) {
    if (Contains(section, center)) {
        return false;
    }
    bool       clear = true;
    const auto low   = center - glm::dvec2(radius);
    const auto high  = center + glm::dvec2(radius);
    VisitEdges(
        section,
        [&](const Bounds& box) {
            return clear && glm::all(glm::lessThanEqual(low, box[1])) &&
                   glm::all(glm::lessThanEqual(box[0], high));
        },
        [&](const Edge& edge) {
            const auto   run = edge.b_ - edge.a_;
            const double t =
                std::clamp(glm::dot(center - edge.a_, run) / glm::dot(run, run), 0.0, 1.0);
            const auto delta = center - (edge.a_ + run * t);
            if (glm::dot(delta, delta) < radius * radius) {
                clear = false;
            }
        });
    return clear;
}

/**
 * @brief Locates a feasible cross-section without overlapping a neighboring branch.
 * @param section Model boundary index.
 * @param proposed Desired support center.
 * @param radius Desired outside branch radius.
 * @param gap XY clearance from the model.
 * @param branches Already routed sections on the destination layer.
 * @return Existing or newly appended branch index, or the disconnected sentinel.
 */
std::size_t PlaceBranch(
    const EdgeIndex&     section,
    glm::dvec2           proposed,
    double               radius,
    double               gap,
    std::vector<Branch>& branches) {
    if (!Clears(section, proposed, radius + gap)) {
        return kUnconnected;
    }
    for (std::size_t i = 0; i < branches.size(); ++i) {
        auto&        branch   = branches[i];
        const double distance = glm::length(branch.center_ - proposed);
        if (distance < radius + branch.radius_) {
            // Merge when the trunk gives the incoming branch broad contact.
            const double widened = std::hypot(radius, branch.radius_);
            if (distance <= std::min(radius, branch.radius_) * 0.80) {
                if (widened <= branch.radius_ * 1.35 &&
                    Clears(section, branch.center_, widened + gap)) {
                    bool touchesNeighbor = false;
                    for (std::size_t j = 0; j < branches.size(); ++j) {
                        if (i != j && glm::length(branch.center_ - branches[j].center_) <
                                          widened + branches[j].radius_) {
                            touchesNeighbor = true;
                            break;
                        }
                    }
                    if (!touchesNeighbor) {
                        branch.radius_ = widened;
                    }
                }
                return i;
            }
            return kUnconnected;
        }
    }
    branches.push_back({proposed, radius});
    return branches.size() - 1;
}

/**
 * @brief Samples overhang rows and stores tip centers at the highest eligible support layer.
 * @param sections Model sections in ascending Z.
 * @param layers Input layer heights.
 * @param options Support separation and sampling settings.
 * @param stop Cooperative cancellation.
 * @param tips Destination lists for local XY tip centers.
 * @return Failure or NONE.
 */
SliceError FindTips(
    std::span<const EdgeIndex>            sections,
    const std::vector<Layer>&             layers,
    const SliceOptions&                   options,
    std::stop_token                       stop,
    std::vector<std::vector<glm::dvec2>>& tips) {
    const double spacing =
        std::max(4.0 * options.line_width_, options.line_width_ / options.support_density_);
    const double gradient = 1.0 / std::tan(options.support_angle_ * std::numbers::pi / 180.0);
    std::size_t  target   = 0;
    std::size_t  tipCount = 0;
    for (std::size_t i = 1; i < layers.size(); ++i) {
        const auto& above = sections[i];
        if (above.edges_.empty()) {
            continue;
        }
        const double ceiling = layers[i].bottom_z_ - options.support_z_gap_ + 1e-9;
        while (target + 1 < i && layers[target + 1].top_z_ <= ceiling) {
            ++target;
        }
        if (layers[target].top_z_ > ceiling) {
            continue;
        }
        const double lateral = (layers[i].sample_z_ - layers[i - 1].sample_z_) * gradient;
        const auto&  box     = above.boxes_[1];
        const auto   bands   = static_cast<std::size_t>(std::ceil((box[1].y - box[0].y) / spacing));
        if (bands > 100000) {
            return {ErrorCode::RESOURCE_LIMIT, "Tree support sampling exceeds its row budget.", i};
        }
        for (std::size_t row = 0; row < bands; ++row) {
            if (stop.stop_requested()) {
                return {ErrorCode::CANCELLED, "Cancelled while sampling tree support tips.", i};
            }
            const double y = std::min(
                box[0].y + (static_cast<double>(row) + 0.5) * spacing,
                (box[1].y + box[0].y + row * spacing) * 0.5);
            const glm::dvec2 start{0.0, y};
            const auto       model = ScanInside(above, start, {1.0, 0.0});
            if (model.empty()) {
                continue;
            }
            const auto below = ScanInside(sections[i - 1], start, {1.0, 0.0});
            const auto near  = ScanCapsules(
                sections[i - 1], start, {1.0, 0.0}, {model.front().x, model.back().y}, lateral);
            const auto gaps = Subtract(Subtract(model, below), near);
            for (const auto span : gaps) {
                if (span.y - span.x < options.line_width_) {
                    continue;
                }
                const auto count = static_cast<std::size_t>(std::ceil((span.y - span.x) / spacing));
                if (tipCount + count > 200000 || tips[target].size() + count > kMaxBranches) {
                    return {ErrorCode::RESOURCE_LIMIT, "Tree support tip limit exceeded.", i};
                }
                for (std::size_t j = 0; j < count; ++j) {
                    const double t = (static_cast<double>(j) + 0.5) / static_cast<double>(count);
                    tips[target].emplace_back(std::lerp(span.x, span.y, t), y);
                }
                tipCount += count;
            }
        }
    }
    return {};
}

/**
 * @brief Reinforces tapered trees when a whole-column elastic bound requires more inertia.
 * @param layers Deposition intervals.
 * @param mechanics Effective material and mechanical assumptions.
 * @param width Nominal shell thickness in millimeters.
 * @param stop Cooperative cancellation.
 * @param tree Anchored sections with valid local radii and accumulated contacts.
 * @return Cancellation or NONE.
 */
SliceError SizeForTreeBuckling(
    const std::vector<Layer>&         layers,
    const TreeSupportMechanics&       mechanics,
    double                            width,
    std::stop_token                   stop,
    std::vector<std::vector<Branch>>& tree) {
    if (mechanics.axial_load_per_tip_n_ == 0.0) {
        return {};
    }

    // For the vertical beam idealization, Cauchy-Schwarz bounds the destabilizing
    // work from each tip by its load times the integral of (tip Z - Z) / (E I).
    // Sum contributions for all tips in each rooted tree. Use I >= pi * width *
    // centerlineRadius^3 to obtain a conservative bound and a closed-form taper.
    const double loadFactor =
        mechanics.safety_factor_ * mechanics.axial_load_per_tip_n_ / mechanics.modulus_mpa_ *
        std::max(
            1.0, mechanics.effective_length_factor_ * mechanics.effective_length_factor_ * 0.25);
    const double        inertiaScale = std::numbers::pi * width;
    std::vector<double> weightedLengths(tree.front().size());
    std::vector<double> existingUtilization(tree.front().size());
    for (std::size_t i = 0; i < tree.size(); ++i) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while checking whole-tree buckling.", i};
        }
        const double height = layers[i].top_z_ - layers[i].bottom_z_;
        const double mid    = layers[i].bottom_z_ + height * 0.5;
        for (std::size_t j = 0; j < tree[i].size(); ++j) {
            auto& branch = tree[i][j];
            if (!branch.anchored_) {
                continue;
            }
            branch.root_ = i == 0 ? j : tree[i - 1][branch.parent_].root_;
            const double demand =
                loadFactor * std::max(0.0, branch.contact_height_sum_ - branch.tip_count_ * mid);
            branch.buckling_weight_ = std::sqrt(std::sqrt(demand));
            weightedLengths[branch.root_] += height * branch.buckling_weight_;
            const double radius = branch.radius_ - width * 0.5;
            existingUtilization[branch.root_] +=
                height * demand / (inertiaScale * radius * radius * radius);
        }
    }

    // The material-minimizing centerline radius is proportional to the fourth
    // root of local demand, or the already-required radius if that is larger.
    // The unconstrained expression provides a passing upper bound on the scale.
    bool needsReinforcement = false;
    for (std::size_t j = 0; j < weightedLengths.size(); ++j) {
        const bool overloaded = existingUtilization[j] > 1.0;
        weightedLengths[j]    = overloaded ? std::cbrt(weightedLengths[j] / inertiaScale) : 0.0;
        needsReinforcement |= overloaded;
    }
    if (!needsReinforcement) {
        return {};
    }
    std::vector<double> lowerScale(weightedLengths.size());
    std::vector<double> trialScale(weightedLengths.size());
    for (int step = 0; step < 16; ++step) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while minimizing tapered support."};
        }
        for (std::size_t j = 0; j < trialScale.size(); ++j) {
            trialScale[j] = std::midpoint(lowerScale[j], weightedLengths[j]);
        }
        std::ranges::fill(existingUtilization, 0.0);
        for (std::size_t i = 0; i < tree.size(); ++i) {
            const double height = layers[i].top_z_ - layers[i].bottom_z_;
            for (const auto& branch : tree[i]) {
                if (!branch.anchored_ || trialScale[branch.root_] == 0.0) {
                    continue;
                }
                const double weight = branch.buckling_weight_;
                const double radius =
                    std::max(branch.radius_ - width * 0.5, trialScale[branch.root_] * weight);
                const double ratio = weight / radius;
                existingUtilization[branch.root_] +=
                    height * weight * ratio * ratio * ratio / inertiaScale;
            }
        }
        for (std::size_t j = 0; j < trialScale.size(); ++j) {
            auto& bound = existingUtilization[j] > 1.0 ? lowerScale[j] : weightedLengths[j];
            bound       = trialScale[j];
        }
    }
    for (std::size_t i = 0; i < tree.size(); ++i) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while reinforcing tapered support.", i};
        }
        for (auto& branch : tree[i]) {
            if (branch.anchored_) {
                branch.radius_ = std::max(
                    branch.radius_,
                    width * 0.5 + weightedLengths[branch.root_] * branch.buckling_weight_);
            }
        }
    }
    return {};
}

/**
 * @brief Sizes an already anchored tube tree under its propagated loads.
 * @param sections Per-layer model geometry for final collision tests.
 * @param layers Deposition intervals.
 * @param options Calibrated material, contact loads, and geometric spacing.
 * @param stop Cooperative cancellation.
 * @param tree Routed, bed-connected branches to resize.
 * @return Failure when the modeled load or geometry cannot be satisfied.
 */
SliceError SizeTree(
    std::span<const EdgeIndex>        sections,
    const std::vector<Layer>&         layers,
    const SliceOptions&               options,
    std::stop_token                   stop,
    std::vector<std::vector<Branch>>& tree) {
    const auto&  mechanics = *options.tree_mechanics_;
    const double width     = options.line_width_;
    for (std::size_t i = tree.size(); i-- > 0;) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while sizing loaded tree sections.", i};
        }
        for (auto& branch : tree[i]) {
            if (!branch.anchored_) {
                if (branch.tip_count_ != 0) {
                    return {
                        ErrorCode::SUPPORT_STABILITY_FAILED,
                        "A loaded tree branch does not reach the bed.",
                        i};
                }
                continue;
            }

            // Loads follow the branch tree, preserving the highest and most eccentric contact.
            const double height = std::max(
                layers[i].top_z_ - layers[i].bottom_z_,
                branch.highest_tip_z_ - layers[i].bottom_z_);
            const auto radius =
                RequiredTreeRadius(mechanics, width, height, branch.tip_offset_, branch.tip_count_);
            if (!radius) {
                return {
                    ErrorCode::SUPPORT_STABILITY_FAILED,
                    "A tree section cannot carry the configured load within the radius limit.",
                    i};
            }
            branch.radius_ = *radius;
            if (i > 0) {
                auto&        parent   = tree[i - 1][branch.parent_];
                const double distance = glm::length(branch.center_ - parent.center_);
                parent.tip_count_ += branch.tip_count_;
                parent.contact_height_sum_ += branch.contact_height_sum_;
                parent.highest_tip_z_ = std::max(parent.highest_tip_z_, branch.highest_tip_z_);
                parent.tip_offset_    = std::max(parent.tip_offset_, branch.tip_offset_ + distance);
            }
        }
    }

    const auto buckling = SizeForTreeBuckling(layers, mechanics, width, stop, tree);
    if (buckling.code_ != ErrorCode::NONE) {
        return buckling;
    }

    // Consecutive hollow walls must overlap. On a fixed tree, propagating the
    // radius lower bounds upward and downward gives the smallest radii satisfying
    // the pairwise taper limits and the modeled loads.
    const auto allowedChange = [width](const Branch& child, const Branch& parent) {
        return 0.85 * width - glm::length(child.center_ - parent.center_);
    };
    for (std::size_t i = tree.size(); --i > 0;) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while tapering loaded tree sections.", i};
        }
        for (const auto& branch : tree[i]) {
            if (!branch.anchored_) {
                continue;
            }
            auto&        parent = tree[i - 1][branch.parent_];
            const double change = allowedChange(branch, parent);
            if (change < 0.0) {
                return {
                    ErrorCode::SUPPORT_STABILITY_FAILED,
                    "Consecutive calibrated tree walls cannot overlap.",
                    i};
            }
            parent.radius_ = std::max(parent.radius_, branch.radius_ - change);
        }
    }
    std::vector<const Branch*> byLeftEdge;
    for (std::size_t i = 0; i < tree.size(); ++i) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while verifying resized tree geometry.", i};
        }
        byLeftEdge.clear();
        for (auto& branch : tree[i]) {
            if (!branch.anchored_) {
                continue;
            }
            if (i > 0) {
                const auto& parent = tree[i - 1][branch.parent_];
                branch.radius_ =
                    std::max(branch.radius_, parent.radius_ - allowedChange(branch, parent));
            }
            if (branch.radius_ > mechanics.maximum_radius_mm_ ||
                !Clears(sections[i], branch.center_, branch.radius_ + options.support_xy_gap_)) {
                return {
                    ErrorCode::SUPPORT_STABILITY_FAILED,
                    "A load-sized tree wall exceeds the radius limit or model clearance.",
                    i};
            }
            byLeftEdge.push_back(&branch);
        }

        // Check only pairs whose expanded X intervals overlap.
        const auto left = [](const Branch* branch) { return branch->center_.x - branch->radius_; };
        std::ranges::sort(byLeftEdge, std::less<>{}, left);
        for (std::size_t j = 0; j < byLeftEdge.size(); ++j) {
            const auto&  branch = *byLeftEdge[j];
            const double right  = branch.center_.x + branch.radius_;
            for (std::size_t k = j + 1; k < byLeftEdge.size() && left(byLeftEdge[k]) < right; ++k) {
                const auto&  other = *byLeftEdge[k];
                const auto   delta = branch.center_ - other.center_;
                const double limit = branch.radius_ + other.radius_ - 1e-8;
                if (glm::dot(delta, delta) < limit * limit) {
                    return {
                        ErrorCode::SUPPORT_STABILITY_FAILED,
                        "Load-sized tree stems overlap in the same layer.",
                        i};
                }
            }
        }
    }
    return {};
}

}

/**
 * @brief Routes support cross-sections downward and emits only rooted branches.
 * @param sections Layer boundaries in print order.
 * @param origin Translation back to input coordinates.
 * @param options Tree angle inputs, distance clearances, and output limits.
 * @param stop Cooperative cancellation.
 * @param layers Path destination.
 * @return Failure or NONE.
 */
SliceError BuildTreeSupports(
    std::span<const EdgeIndex> sections,
    glm::dvec2                 origin,
    const SliceOptions&        options,
    std::stop_token            stop,
    std::vector<Layer>&        layers) {
    if (options.support_density_ == 0.0 || layers.size() < 2) {
        return {};
    }

    std::vector<std::vector<glm::dvec2>> tips(layers.size());
    const auto                           status = FindTips(sections, layers, options, stop, tips);
    if (status.code_ != ErrorCode::NONE) {
        return status;
    }

    constexpr std::array<glm::dvec2, 9> kMoves{
        {
         {0, 0},
         {1, 0},
         {-1, 0},
         {0, 1},
         {0, -1},
         {0.7071, 0.7071},
         {-0.7071, 0.7071},
         {0.7071, -0.7071},
         {-0.7071, -0.7071},
         }
    };
    const double                     width      = options.line_width_;
    const bool                       calibrated = options.tree_mechanics_.has_value();
    const double                     tipRadius  = width * (calibrated ? 1.2 : 1.6);
    const double                     gap        = options.support_xy_gap_;
    std::vector<std::vector<Branch>> tree(layers.size());
    std::size_t                      nodeCount = 0;
    for (std::size_t i = layers.size(); i-- > 0;) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while routing tree support.", i};
        }
        auto& here = tree[i];
        if (i + 1 < layers.size()) {
            auto&        above  = tree[i + 1];
            const double height = layers[i + 1].top_z_ - layers[i + 1].bottom_z_;
            const double step   = std::min(height * 0.55, width * 0.40);
            for (auto& branch : above) {
                // Reserve model clearance for the printable core. The calibrated pass determines
                // the actual taper after the contacts are routed.
                const double widened =
                    calibrated ? tipRadius : std::min(branch.radius_ + height * 0.08, width * 5.0);
                if (calibrated) {
                    branch.parent_ = PlaceBranch(sections[i], branch.center_, widened, gap, here);
                    if (branch.parent_ != kUnconnected) {
                        continue;
                    }
                }
                // Steer toward already routed nearby trunks, then try local escape directions.
                glm::dvec2 steer(0.0);
                double     nearby = width * 8.0;
                for (const auto& trunk : here) {
                    const auto   delta    = trunk.center_ - branch.center_;
                    const double distance = glm::length(delta);
                    if (distance > 0.0 && distance < nearby) {
                        nearby = distance;
                        steer  = delta / distance;
                    }
                }
                if (nearby < width * 8.0) {
                    branch.parent_ =
                        PlaceBranch(sections[i], branch.center_ + steer * step, widened, gap, here);
                }
                for (const auto move : kMoves) {
                    if (branch.parent_ != kUnconnected) {
                        break;
                    }
                    branch.parent_ =
                        PlaceBranch(sections[i], branch.center_ + move * step, widened, gap, here);
                }
            }
        }
        for (const auto point : tips[i]) {
            const auto tip = PlaceBranch(sections[i], point, tipRadius, gap, here);
            if (calibrated) {
                if (tip == kUnconnected) {
                    return {
                        ErrorCode::SUPPORT_STABILITY_FAILED,
                        "A sampled loaded contact cannot be routed at the required clearance.",
                        i};
                }
                ++here[tip].tip_count_;
                here[tip].contact_height_sum_ += layers[i].top_z_;
                here[tip].highest_tip_z_ = layers[i].top_z_;
                here[tip].tip_offset_ =
                    std::max(here[tip].tip_offset_, glm::length(here[tip].center_ - point));
            }
        }
        nodeCount += here.size();
        if (here.size() > kMaxBranches || nodeCount > 500000) {
            return {ErrorCode::RESOURCE_LIMIT, "Tree support route budget exceeded.", i};
        }
    }

    for (std::size_t i = 0; i < layers.size(); ++i) {
        for (auto& branch : tree[i]) {
            branch.anchored_ =
                i == 0 || (branch.parent_ != kUnconnected && tree[i - 1][branch.parent_].anchored_);
        }
    }
    if (calibrated) {
        const auto sized = SizeTree(sections, layers, options, stop, tree);
        if (sized.code_ != ErrorCode::NONE) {
            return sized;
        }
    }

    for (std::size_t i = 0; i < layers.size(); ++i) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while emitting tree supports.", i};
        }
        auto& paths = layers[i].paths_;
        for (const auto& branch : tree[i]) {
            if (!branch.anchored_) {
                continue;
            }
            if (paths.size() >= options.max_paths_per_layer_) {
                return {ErrorCode::RESOURCE_LIMIT, "Tree support path limit exceeded.", i};
            }
            const auto   center = origin + branch.center_;
            const double radius = branch.radius_ - width * 0.5;
            Toolpath     wall{{}, PathRole::SUPPORT, width, true};
            wall.support_form_ = SupportForm::TREE;
            const auto corners = std::max<std::size_t>(
                12,
                static_cast<std::size_t>(
                    std::ceil(2.0 * std::numbers::pi * radius / (0.45 * width))));
            wall.points_.reserve(corners);
            for (std::size_t k = 0; k < corners; ++k) {
                const double angle = 2.0 * std::numbers::pi * static_cast<double>(k) / corners;
                wall.points_.push_back(
                    center + radius * glm::dvec2(std::cos(angle), std::sin(angle)));
            }
            paths.push_back(std::move(wall));
        }
    }
    return {};
}

}
