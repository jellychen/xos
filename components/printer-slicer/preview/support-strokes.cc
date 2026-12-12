/**
 * @file
 * @brief Sweeps the actual support stroke widths into independently extractable layer geometry.
 */

#include "support-strokes.h"

#include "../geometry/extrusion-segments.h"
#include "../geometry/path-widths.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace XOS::PrinterSlicer::Detail {

namespace {

/**
 * @brief Emits a closed stadium prism with four facets per rounded end and flat side normals.
 * @param a Start of the depositing move.
 * @param b End of the depositing move.
 * @param distance Move length in millimeters.
 * @param width Actual segment width in millimeters.
 * @param layer Bottom and top of the deposited layer.
 * @param limit Maximum triangle count across all selected layers.
 * @param mesh Destination, with outward counterclockwise faces.
 * @return False if the prism would exceed the budget.
 */
bool AppendBead(
    glm::dvec2   a,
    glm::dvec2   b,
    double       distance,
    double       width,
    const Layer& layer,
    std::size_t  limit,
    PreviewMesh& mesh) {
    constexpr double                    kDiagonal = std::numbers::sqrt2 / 2.0;
    constexpr std::array<glm::dvec2, 5> kArc{
        {{0, -1}, {kDiagonal, -kDiagonal}, {1, 0}, {kDiagonal, kDiagonal}, {0, 1}}
    };
    constexpr std::uint32_t kRing = 2 * kArc.size();
    if (mesh.indices_.size() / 3 + 4 * kRing - 4 > limit) {
        return false;
    }
    const auto                    axis = (b - a) * (0.5 * width / distance);
    const glm::dvec2              normal{-axis.y, axis.x};
    std::array<glm::dvec2, kRing> ring;
    for (std::size_t j = 0; j < kArc.size(); ++j) {
        const auto delta      = axis * kArc[j].x + normal * kArc[j].y;
        ring[j]               = b + delta;
        ring[j + kArc.size()] = a - delta;
    }
    const auto base = static_cast<std::uint32_t>(mesh.positions_.size());
    for (bool top : {false, true}) {
        const double z = top ? layer.top_z_ : layer.bottom_z_;
        for (const auto point : ring) {
            mesh.positions_.emplace_back(point, z);
            mesh.normals_.emplace_back(0, 0, top ? 1 : -1);
        }
        const auto start = top ? base + kRing : base;
        for (std::uint32_t j = 1; j + 1 < kRing; ++j) {
            mesh.indices_.insert(
                mesh.indices_.end(),
                {start, start + j + (top ? 0u : 1u), start + j + (top ? 1u : 0u)});
        }
    }
    for (std::uint32_t j = 0; j < kRing; ++j) {
        const auto low     = ring[j];
        const auto high    = ring[(j + 1) % kRing];
        const auto along   = high - low;
        const auto outward = glm::normalize(glm::dvec2(along.y, -along.x));
        const auto side    = static_cast<std::uint32_t>(mesh.positions_.size());
        mesh.positions_.insert(
            mesh.positions_.end(),
            {
                { low, layer.bottom_z_},
                {high, layer.bottom_z_},
                {high,    layer.top_z_},
                { low,    layer.top_z_}
        });
        mesh.normals_.insert(mesh.normals_.end(), 4, glm::vec3(outward, 0.0f));
        mesh.indices_.insert(
            mesh.indices_.end(), {side, side + 1, side + 2, side, side + 2, side + 3});
    }
    return true;
}

}

/**
 * @brief Extracts both structural and interface beads using G-code segment traversal.
 * @param layer Print interval and source toolpaths.
 * @param options Cancellation and output triangle cap.
 * @param mesh Destination for complete depositing segments.
 * @return NONE on success, or a structured failure.
 */
SliceError
AppendSupportStrokes(const Layer& layer, const PreviewOptions& options, PreviewMesh& mesh) {
    const double height = layer.top_z_ - layer.bottom_z_;
    for (const auto& path : layer.paths_) {
        if (options.stop_.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while extracting support geometry."};
        }
        if (!IsSupport(path.role_)) {
            continue;
        }
        if (path.points_.size() < (path.closed_ ? 3u : 2u) || !HasValidWidths(path, height) ||
            !std::ranges::all_of(path.points_, [](glm::dvec2 point) {
                return std::abs(point.x) <= 2e6 && std::abs(point.y) <= 2e6;
            })) {
            return {ErrorCode::INVALID_TOOLPATH, "Invalid deposited support geometry."};
        }
        const bool complete = VisitExtrusionSegments(
            path, false, [&](glm::dvec2 a, glm::dvec2 b, double distance, double width) {
                return !options.stop_.stop_requested() &&
                       AppendBead(a, b, distance, width, layer, options.triangle_limit_, mesh);
            });
        if (!complete) {
            return options.stop_.stop_requested() ? SliceError{ErrorCode::CANCELLED, "Cancelled while extracting support geometry."} :
                SliceError{ErrorCode::RESOURCE_LIMIT, "Support mesh triangle budget exceeded."};
        }
    }
    return {};
}

}
