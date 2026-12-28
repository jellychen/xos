/**
 * @file sheet-view.cc
 * @brief Resolves exact and display-based face picks on retained sheets.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "sheet-view.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/query/body-query.h"

#include <algorithm>
#include <limits>

namespace XOS::TS::Solid {

namespace {
using Point = glm::dvec3;
using Picks = std::vector<std::size_t>;

/**
 * @brief Finds the nearest bounded face of each point when every support is measurable.
 * @param view Borrowed selection.
 * @param points Finite picks.
 * @return Ordered local indices or no result if display fallback is needed.
 */
std::optional<Picks> ExactPicks(SheetView view, std::span<const Point> points) {
    BodyQuery           query(view.Source().Native());
    Picks               ids(points.size());
    std::vector<double> best(points.size(), std::numeric_limits<double>::infinity());
    for (std::size_t i = 0; i < view.Size(); ++i) {
        const auto distances = query.FaceDistances(view.Face(i)->first, points);
        if (!distances) {
            return {};
        }
        for (std::size_t j = 0; j < points.size(); ++j) {
            if ((*distances)[j] < best[j]) {
                best[j] = (*distances)[j];
                ids[j]  = i;
            }
        }
    }
    return ids;
}
}

/**
 * @brief Applies exact point measurements or the triangle corner and centroid selection rule.
 * @param points World picks in user order.
 * @param display Whether to bypass exact measurement for face copying.
 * @return Local face indices or no result on invalid or unresolved input.
 */
std::optional<std::vector<std::size_t>> SheetView::Pick(std::span<const Point> points, bool display)
    const {
    if (!Size() || points.size() > 10000 ||
        !std::ranges::all_of(points, [](Point p) { return Detail::Finite(p); })) {
        return {};
    }
    if (points.empty()) {
        return Picks{};
    }
    if (!display) {
        if (auto exact = ExactPicks(*this, points)) {
            return exact;
        }
    }

    const auto& body   = source_.Native();
    const auto  bounds = body.Bounds();
    if (!bounds) {
        return {};
    }
    const auto [low, high] = *bounds;
    const double tolerance = glm::length(high - low) * 2.e-3;
    const auto   center    = .5 * (low + high);
    const auto   mesh =
        sheet_ ? sheet_->Triangulate(tolerance, center) : body.Triangulate(tolerance, center);
    /*
     * Flat bodies keep triangle ownership on the snapshot. Curved meshes
     * and compacted sheets carry their own labels.
     */
    const auto labels = mesh.triangle_faces_.empty()
                            ? body.TriangleFaces()
                            : std::span<const std::uint32_t>(mesh.triangle_faces_);
    if (!mesh || mesh.triangles_.empty() || labels.size() != mesh.triangles_.size()) {
        return {};
    }

    /*
     * Match the recorded display picks, including the first triangle on ties.
     * Generate the display once for the whole batch of points.
     */
    Picks               ids(points.size(), Size());
    std::vector<double> best(points.size(), std::numeric_limits<double>::infinity());
    for (std::size_t i = 0; i < mesh.triangles_.size(); ++i) {
        const auto t      = mesh.triangles_[i];
        const auto a      = mesh.origin_ + Point(mesh.positions_[t.x]);
        const auto b      = mesh.origin_ + Point(mesh.positions_[t.y]);
        const auto c      = mesh.origin_ + Point(mesh.positions_[t.z]);
        const auto middle = (a + b + c) / 3.;
        for (std::size_t j = 0; j < points.size(); ++j) {
            const auto   p = points[j];
            const double d = std::min(
                {glm::distance(middle, p),
                 glm::distance(a, p),
                 glm::distance(b, p),
                 glm::distance(c, p)});
            if (d < best[j]) {
                best[j] = d;
                ids[j]  = labels[i];
            }
        }
    }
    if (std::ranges::find(ids, Size()) != ids.end()) {
        return {};
    }
    return ids;
}

}
