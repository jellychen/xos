/**
 * @file
 * @brief Routes obstacle-checked branches from sampled overhangs to the build plate.
 */

#include "tree-supports.h"

#include "../../geometry/extrusion-segments.h"
#include "../../geometry/scan-line.h"
#include "../../geometry/segment-distance.h"
#include "../../physics/tree-load-path.h"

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
 * @brief Maximum planar displacement of one vertex on the five-decimal command grid.
 */
constexpr double kVertexRounding = 0.5 * std::numbers::sqrt2 * kPositionStep;

/**
 * @brief Measures available space around a proposed tube center outside the solid.
 * @param section Model boundary index.
 * @param center Local disk center.
 * @param radius Maximum search distance including the requested XY gap.
 * @param testOnly Stop the search at the first boundary inside the disk.
 * @return Squared distance capped at radius squared, or any smaller witness in test mode.
 */
[[nodiscard]] double
BoundaryDistanceSquared(const EdgeIndex& section, glm::dvec2 center, double radius, bool testOnly) {
    const double cap     = radius * radius;
    double       nearest = cap;
    VisitEdges(
        section,
        [&](const Bounds& box) {
            if (testOnly && nearest < cap) {
                return false;
            }
            const auto delta = glm::clamp(center, box[0], box[1]) - center;
            return glm::dot(delta, delta) < nearest;
        },
        [&](const Edge& edge) {
            nearest = std::min(nearest, PointDistanceSquared(center, edge.a_, edge.b_));
        });
    return nearest;
}

/**
 * @brief Tests whether a circular branch section clears solid material and all edges.
 * @param section Model boundary index.
 * @param center Local disk center.
 * @param radius Radius including the requested XY gap.
 * @return True if the expanded footprint lies outside the model.
 */
[[nodiscard]] bool Clears(const EdgeIndex& section, glm::dvec2 center, double radius) {
    return !Contains(section, center) &&
           BoundaryDistanceSquared(section, center, radius, true) >= radius * radius;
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
    const EdgeIndex&            section,
    glm::dvec2                  proposed,
    double                      radius,
    double                      gap,
    std::vector<SupportBranch>& branches) {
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
    StopToken                             stop,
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
 * @brief Splits the available distance between neighboring tubes before one constrained retry.
 * @param tree Previously solved branches. Only their radius limits change.
 * @param stop Cooperative cancellation token.
 * @return NONE or cancellation before a new solution has been attempted.
 */
[[nodiscard]] SliceError LimitNeighborRadii(
    std::vector<std::vector<SupportBranch>>& tree,
    StopToken                                stop) {
    std::vector<SupportBranch*> ordered;
    for (std::size_t i = 0; i < tree.size(); ++i) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while spacing neighboring tree supports.", i};
        }

        /*
         * Sort by the fixed centers. Shrinking the bounds during the sweep cannot
         * invalidate their order. The initial maximum bounds all remaining neighbors.
         */
        ordered.clear();
        double largest = 0.0;
        for (auto& branch : tree[i]) {
            if (branch.anchored_) {
                ordered.push_back(&branch);
                largest = std::max(largest, branch.radius_limit_);
            }
        }
        std::ranges::sort(
            ordered, std::less<>{}, [](const SupportBranch* branch) { return branch->center_.x; });
        for (std::size_t j = 0; j < ordered.size(); ++j) {
            auto& a = *ordered[j];
            for (std::size_t k = j + 1; k < ordered.size(); ++k) {
                auto&      b     = *ordered[k];
                const auto delta = b.center_ - a.center_;
                if (delta.x >= a.radius_limit_ + largest + 2.0 * kVertexRounding) {
                    break;
                }
                const double sum = a.radius_limit_ + b.radius_limit_ + 2.0 * kVertexRounding;
                if (glm::dot(delta, delta) >= sum * sum) {
                    continue;
                }

                /*
                 * Preserve both solved radii wherever they already fit. When they
                 * conflict, share the space equally unless one tube needs less.
                 */
                const double distance = glm::length(delta) - 2.0 * kVertexRounding;
                const auto   edge     = distance - b.radius_;
                const double split    = std::clamp(
                    distance * 0.5, std::min(a.radius_, edge), std::max(a.radius_, edge));
                a.radius_limit_ = std::min(a.radius_limit_, split);
                b.radius_limit_ = std::min(b.radius_limit_, distance - split);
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
    std::span<const EdgeIndex>               sections,
    const std::vector<Layer>&                layers,
    const SliceOptions&                      options,
    StopToken                                stop,
    std::vector<std::vector<SupportBranch>>& tree) {
    auto         mechanics = *options.ActiveSupportMechanics();
    const double width     = options.line_width_;
    const double core      = 1.2 * width;

    /*
     * A vertex can move inward on export. For centerline radius c the annular
     * inertia is proportional to c(c² + width²/4). Its fractional loss is bounded
     * by the cubic loss at the smallest printable c. Reserve that amount in the
     * internal solve without changing the user's calibrated load factors.
     */
    const double center = core - 0.5 * width;
    mechanics.safety_factor_ *= std::pow(center / (center - kVertexRounding), 3);
    mechanics.maximum_radius_mm_ = std::max(core, mechanics.maximum_radius_mm_ - kVertexRounding);
    const double clearance       = options.support_xy_gap_ + 2.0 * kVertexRounding;
    const double search          = mechanics.maximum_radius_mm_ + clearance;

    /*
     * Placement has already proved that the core clears the model. Bound reinforcement
     * by the nearest edge so the solver can move stiffness to less constrained layers.
     * Round inwards at a tangent and keep the verified minimum printable tube.
     */
    for (std::size_t i = 0; i < tree.size(); ++i) {
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while measuring tree clearances.", i};
        }
        for (auto& branch : tree[i]) {
            if (!branch.anchored_) {
                continue;
            }
            const double squared =
                BoundaryDistanceSquared(sections[i], branch.center_, search, false);
            branch.radius_limit_ = squared < search * search
                                       ? std::max(core, std::sqrt(squared) - clearance)
                                       : mechanics.maximum_radius_mm_;
        }
    }

    /*
     * Allow asymmetric stems their full measured clearance first. Only a detected
     * collision pays for a second solve with coupled spacing limits.
     */
    bool       collision = false;
    const auto solve     = [&]() -> SliceError {
        const auto sized = SizeLoadedTree(layers, mechanics, width, stop, tree);
        if (sized.code_ != ErrorCode::NONE) {
            return sized;
        }
        std::vector<const SupportBranch*> byLeftEdge;
        for (std::size_t i = 0; i < tree.size(); ++i) {
            if (stop.stop_requested()) {
                return {
                    ErrorCode::CANCELLED, "Cancelled while verifying resized tree geometry.", i};
            }
            byLeftEdge.clear();
            for (auto& branch : tree[i]) {
                if (!branch.anchored_) {
                    continue;
                }
                if (branch.radius_ > mechanics.maximum_radius_mm_ ||
                    !Clears(
                        sections[i], branch.center_, branch.radius_ + options.support_xy_gap_)) {
                    return {
                        ErrorCode::SUPPORT_STABILITY_FAILED,
                        "A load-sized tree wall exceeds the radius limit or model clearance.",
                        i};
                }
                byLeftEdge.push_back(&branch);
            }

            /*
             * Check only pairs whose expanded X intervals overlap.
             */
            const auto left = [](const SupportBranch* branch) {
                return branch->center_.x - branch->radius_;
            };
            std::ranges::sort(byLeftEdge, std::less<>{}, left);
            for (std::size_t j = 0; j < byLeftEdge.size(); ++j) {
                const auto&  branch = *byLeftEdge[j];
                const double right  = branch.center_.x + branch.radius_;
                for (std::size_t k = j + 1; k < byLeftEdge.size() && left(byLeftEdge[k]) < right;
                     ++k) {
                    const auto&  other = *byLeftEdge[k];
                    const auto   delta = branch.center_ - other.center_;
                    const double limit =
                        branch.radius_ + other.radius_ + 2.0 * kVertexRounding - 1e-8;
                    if (glm::dot(delta, delta) < limit * limit) {
                        collision = true;
                        return {
                            ErrorCode::SUPPORT_STABILITY_FAILED,
                            "Load-sized tree stems overlap in the same layer.",
                            i};
                    }
                }
            }
        }
        return {};
    };
    const auto status = solve();
    if (!collision) {
        return status;
    }
    const auto limited = LimitNeighborRadii(tree, stop);
    return limited.code_ == ErrorCode::NONE ? solve() : limited;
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
    StopToken                  stop,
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
    const double width      = options.line_width_;
    const bool   calibrated = options.ActiveSupportMechanics() != nullptr;
    const double tipRadius  = width * (calibrated ? 1.2 : 1.6);
    const double gap        = options.support_xy_gap_;
    std::vector<std::vector<SupportBranch>> tree(layers.size());
    std::size_t                             nodeCount = 0;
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
