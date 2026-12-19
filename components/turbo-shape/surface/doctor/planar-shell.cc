/**
 * @file planar-shell.cc
 * @brief Applies geometric bounds for offset changes over an unchanged planar footprint.
 */

#include "planar-shell.h"

#include "options.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace XOS::TS::Surface::Doctor {

/**
 * @brief Selects strictly convex projected faces with a common directed coordinate axis.
 * @param source Clean input surface with verified boundary cycles and no contacts.
 * @param controls Signed front directions paired with source points.
 * @return Domain bounds, or a disabled certificate when full checks are needed.
 */
PlanarShell PlanarShell::Measure(
    const Mesh&                                   source,
    std::span<const DeformationOps::ShellControl> controls) {
    if (controls.empty() || controls.size() != source.VerticesCount() ||
        source.HasFaceProperty("f:normal") || source.HasVertexProperty("v:normal")) {
        return {};
    }
    const auto&  first = controls.front();
    const int    axis  = first.normal_.x != 0 ? 0 : first.normal_.y != 0 ? 1 : 2;
    const int    u = (axis + 1) % 3, v = (axis + 2) % 3;
    const double sign = first.normal_[axis] > 0 ? 1 : -1;
    glm::dvec2   low(std::numeric_limits<double>::infinity()), high(-low);
    for (const auto& c : controls) {
        if (c.start_[axis] != first.start_[axis] || c.normal_[u] != 0 || c.normal_[v] != 0 ||
            !(sign * c.normal_[axis] > 0)) {
            return {};
        }
        const glm::dvec2 xy(c.start_[u], c.start_[v]);
        low  = glm::min(low, xy);
        high = glm::max(high, xy);
    }

    /*
     * A strictly convex projection admits either quad diagonal. Larger polygons
     * keep their projection when the height variation is small relative to 2A/P.
     */
    const auto point = [&](Vertex vertex) {
        const auto& p = source.GetPosition(vertex);
        return glm::dvec2(p[u], p[v]);
    };
    const auto cross = [sign](glm::dvec2 a, glm::dvec2 b) {
        return sign * (a.x * b.y - a.y * b.x);
    };
    PlanarShell bounds;
    bounds.axis_    = axis;
    bounds.sign_    = sign;
    bounds.span_    = glm::length(high - low);
    bounds.feature_ = bounds.span_;
    for (auto f : source.Faces()) {
        const auto start     = source.GetHalfedge(f);
        const auto origin    = point(source.FromVertex(start));
        auto       a         = origin;
        auto       previous  = a - point(source.FromVertex(source.PrevHalfedge(start)));
        double     perimeter = 0, twiceArea = 0;
        for (auto h : source.Halfedges(f)) {
            const auto b    = point(source.ToVertex(h));
            const auto side = b - a;
            if (!(cross(previous, side) > 0)) {
                return {};
            }
            const auto length = glm::length(side);
            bounds.feature_   = std::min(bounds.feature_, length);
            perimeter += length;
            twiceArea += cross(a - origin, side);
            previous = side;
            a        = b;
        }
        bounds.feature_ = std::min(bounds.feature_, twiceArea / perimeter);
    }
    return bounds;
}

/**
 * @brief Verifies an orientation-preserving position edit without rebuilding a contact tree.
 * @param result Unpublished branch whose in-plane coordinates cannot change.
 * @param front Front samples in the original session.
 * @param back Back samples in the original session.
 * @return True when both height fields and all connecting trapezoids remain disjoint.
 */
bool PlanarShell::Covers(
    const Mesh&                                   result,
    std::span<const DeformationOps::ShellControl> front,
    std::span<const DeformationOps::ShellControl> back) const {
    if (axis_ < 0) {
        return false;
    }
    const auto range = [&](std::span<const DeformationOps::ShellControl> layer) {
        double low = std::numeric_limits<double>::infinity(), high = -low;
        for (const auto& c : layer) {
            const double h = sign_ * result.GetPosition(c.vertex_)[axis_];
            low            = std::min(low, h);
            high           = std::max(high, h);
        }
        return std::pair{low, high};
    };
    const auto [topLow, topHigh]       = range(front);
    const auto [bottomLow, bottomHigh] = range(back);
    const double gap                   = topLow - bottomHigh;
    const double extent                = topHigh - bottomLow;
    const double tolerance = Doctor::Options{}.relative_tolerance_ * std::hypot(span_, extent);

    /*
     * Positive separation keeps every cap triangle on its own side. Each wall
     * projects to one original boundary segment, so only neighbors can meet.
     * Cap projected area is unchanged and the transverse area vector is at most
     * twice perimeter times height spread. A wall has twice area >= 2*edge*gap.
     * The margins keep edge lengths, effective altitudes and volumes above
     * inspection thresholds even after rounding on either layer.
     */
    return gap > 8 * tolerance && feature_ > 8 * tolerance && extent <= span_ &&
           extent <= 2 * gap && std::max(topHigh - topLow, bottomHigh - bottomLow) < feature_ / 8;
}

}
