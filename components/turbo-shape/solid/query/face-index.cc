/**
 * @file face-index.cc
 * @brief Builds a compact stackless face hierarchy for a body snapshot.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "face-index.h"

#include "solid/affine/orthogonal.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Searches the sparse set of large polygon indices in face order.
 * @param face Native face index.
 * @return Matching contour or null.
 */
const ContourIndex* FaceIndex::Contour(std::size_t face) const noexcept {
    const auto it =
        std::lower_bound(contours_.begin(), contours_.end(), face, [](const auto& entry, auto f) {
            return entry.face_ < f;
        });
    return it != contours_.end() && it->face_ == face ? &*it : nullptr;
}

/**
 * @brief Clips the forward ray, treating parallel slabs without division by zero.
 * @param origin Starting point.
 * @param direction Normalized direction.
 * @param pad Extra space around the box.
 * @param reach Inclusive upper distance.
 * @return True for a potentially reachable box.
 */
bool FaceBox::Reached(glm::dvec3 origin, glm::dvec3 direction, double pad, double reach)
    const noexcept {
    double begin = 0.;
    for (int i = 0; i < 3; ++i) {
        const double a = low_[i] - pad - origin[i], b = high_[i] + pad - origin[i],
                     d = direction[i];
        if (d == 0.) {
            if (a > 0. || b < 0.) {
                return false;
            }
            continue;
        }
        begin = std::max(begin, (d < 0. ? b : a) / d);
        reach = std::min(reach, (d < 0. ? a : b) / d);
        if (begin > reach) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Includes vertex and positive homogeneous control hulls in conservative face boxes.
 * @param body Valid source snapshot.
 */
FaceIndex::FaceIndex(const Body& body) : body_(body), round_(ReadCompleteRoundProfile(body)) {
    const auto&          shell = body.Shell();
    const auto&          g     = shell.geometry_;
    const auto           count = shell.faces_.size();
    std::vector<FaceBox> leaves(count);
    normals_.resize(count);
    polygon_.resize(count);
    if (g && !round_) {
        sweep_ = SweepQuery::Read(body);
        projectors_.resize(count);
    }
    for (std::size_t f = 0; f < count; ++f) {
        auto& box      = leaves[f];
        box.face_      = f;
        const auto add = [&](glm::dvec3 p) {
            box.low_  = glm::min(box.low_, p);
            box.high_ = glm::max(box.high_, p);
        };
        bool       bounded = true;
        const auto include = [&](std::span<const glm::dvec4> controls) {
            for (const auto h : controls) {
                if (!(h.w > 0.)) {
                    bounded = false;
                    return;
                }
                add(glm::dvec3(h) / h.w);
            }
        };
        const auto* plane = Plane(f);
        if (plane) {
            auto normal = glm::cross(plane->du_, plane->dv_);
            // Unitize divides each component directly. Reciprocal multiplication can
            // move an axis-aligned projection even when its coordinates are exact.
            if (!Unitize(normal)) {
                normal = glm::normalize(glm::cross(plane->du_, plane->dv_));
            }
            normals_[f] = normal;
            if (g && g->reversed_[f]) {
                normals_[f] = -normals_[f];
            }
            polygon_[f] = true;
        } else {
            const auto& surface = g->surfaces_[f];
            if (const auto* net = surface.ControlNet()) {
                include(net->controls_);
            } else {
                bounded = false;
            }
            if (!round_) {
                projectors_[f] = std::make_unique<SurfaceProjector>(surface);
            }
        }
        for (const auto& use : body.FaceEdges(f)) {
            add(shell.vertices_[use.vertex_]);
            if (g && g->curves_[use.edge_]) {
                polygon_[f] = false;
                include(g->curves_[use.edge_]->Controls());
            }
        }
        if (polygon_[f] && body.FaceEdges(f).size() >= 32) {
            contours_.emplace_back(body, f);
        }

        /*
         * Retain tight limits before adding traversal padding. Once a curved
         * face or edge is found, no later polygon can restore this guarantee.
         */
        if (!polygon_[f]) {
            polygon_bounds_.reset();
        } else if (!f) {
            polygon_bounds_ = std::array{box.low_, box.high_};
        } else if (polygon_bounds_) {
            auto& [low, high] = *polygon_bounds_;
            low               = glm::min(low, box.low_);
            high              = glm::max(high, box.high_);
        }

        /*
         * Keep unknown supports in every traversal. Positive-weight hulls are
         * expanded for rounding at large translations and for sewn trim gaps.
         */
        if (!bounded) {
            box.high_ = glm::dvec3(std::numeric_limits<double>::max());
            box.low_  = -box.high_;
        } else {
            const auto pad = 32. * std::numeric_limits<double>::epsilon() *
                                 (1. + glm::max(glm::abs(box.low_), glm::abs(box.high_))) +
                             (g ? g->gap_ : 0.);
            box.low_ -= pad;
            box.high_ += pad;
        }
    }
    if (count) {
        tree_.reserve(2 * count - 1);
        Build(leaves);
    }
}

/**
 * @brief Writes a parent before both children and records the next sibling.
 * @param leaves Nonempty range partitioned in place.
 */
void FaceIndex::Build(std::span<FaceBox> leaves) {
    const auto root = tree_.size();
    auto&      node = tree_.emplace_back(leaves.front());
    node.skip_      = root + 2 * leaves.size() - 1;
    if (leaves.size() == 1) {
        return;
    }
    for (const auto& box : leaves.subspan(1)) {
        node.low_  = glm::min(node.low_, box.low_);
        node.high_ = glm::max(node.high_, box.high_);
    }
    const auto range  = node.high_ - node.low_;
    const int  axis   = range.x >= range.y && range.x >= range.z ? 0 : range.y >= range.z ? 1 : 2;
    const auto middle = leaves.size() / 2;
    const auto center = [axis](const FaceBox& box) {
        return std::midpoint(box.low_[axis], box.high_[axis]);
    };
    std::nth_element(
        leaves.begin(), leaves.begin() + middle, leaves.end(), [&](const auto& a, const auto& b) {
            return center(a) < center(b);
        });
    Build(leaves.first(middle));
    Build(leaves.subspan(middle));
}

}
