/**
 * @file
 * @brief Tessellates layer contours as renderable slabs with holes.
 */

#include "../preview-mesh.h"

#include "support-strokes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

#include <glm/geometric.hpp>

namespace XOS::PrinterSlicer {

namespace {

/**
 * @brief Records a nonhorizontal side as a function of Y throughout its sweep interval.
 */
struct SweepEdge {
    /**
     * @brief Endpoint at the lower sweep coordinate.
     */
    glm::dvec2 low_;
    /**
     * @brief Endpoint at the upper sweep coordinate.
     */
    glm::dvec2 high_;
};

/**
 * @brief Emits the nondegenerate triangles of an outward-facing quadrilateral.
 * @param points Counterclockwise face vertices as seen from outside.
 * @param normal Outward unit normal for the face.
 * @param limit Maximum number of triangles across the current mesh.
 * @param mesh Destination for vertices and indexed triangles.
 * @return False when emitting the face would exhaust the budget.
 */
bool AddQuad(
    const std::array<glm::dvec3, 4>& points,
    glm::vec3                        normal,
    std::size_t                      limit,
    PreviewMesh&                     mesh) {
    const auto nonzero = [&](std::size_t a, std::size_t b, std::size_t c) {
        const auto area = glm::cross(points[b] - points[a], points[c] - points[a]);
        return glm::dot(area, glm::dvec3(normal)) > 0.0;
    };
    const bool first  = nonzero(0, 1, 2);
    const bool second = nonzero(0, 2, 3);
    if (!first && !second) {
        return true;
    }
    constexpr std::array<std::array<std::uint32_t, 3>, 2> kFaces{
        {{0, 1, 2}, {0, 2, 3}}
    };
    if (mesh.indices_.size() / 3 + static_cast<unsigned>(first) + static_cast<unsigned>(second) >
        limit) {
        return false;
    }

    const auto start = static_cast<std::uint32_t>(mesh.positions_.size());
    mesh.positions_.insert(mesh.positions_.end(), points.begin(), points.end());
    mesh.normals_.insert(mesh.normals_.end(), points.size(), normal);
    for (std::size_t i = 0; i < kFaces.size(); ++i) {
        if (i == 0 ? first : second) {
            for (const auto point : kFaces[i]) {
                mesh.indices_.push_back(start + point);
            }
        }
    }
    return true;
}

/**
 * @brief Interpolates the exact edge endpoints at band boundaries.
 * @param edge Nonhorizontal sweep edge.
 * @param y Coordinate within the edge's span, in millimeters.
 * @return Interpolated X coordinate in millimeters.
 */
double XAt(const SweepEdge& edge, double y) noexcept {
    return std::lerp(edge.low_.x, edge.high_.x, (y - edge.low_.y) / (edge.high_.y - edge.low_.y));
}

/**
 * @brief Adds oriented sides and trapezoid caps for a layer.
 * @param layer Normalized model section.
 * @param options Geometry budget and stop token.
 * @param mesh Destination geometry.
 * @return Failure or NONE.
 */
SliceError BuildSlab(const Layer& layer, const PreviewOptions& options, PreviewMesh& mesh) {
    const double lowZ  = layer.bottom_z_;
    const double highZ = layer.top_z_;
    std::vector<SweepEdge> edges;
    std::vector<double>    heights;
    for (const auto& contour : layer.contours_) {
        const auto& points = contour.points_;
        if (points.size() < 3) {
            return {ErrorCode::INVALID_CONTOUR, "Preview ring has fewer than three vertices."};
        }

        double     area      = 0.0;
        const auto reference = points.front();
        for (std::size_t i = 0; i < points.size(); ++i) {
            if (options.stop_.stop_requested()) {
                return {ErrorCode::CANCELLED, "Cancelled while tessellating preview sides."};
            }
            const auto a = points[i];
            const auto b = points[(i + 1) % points.size()];
            if (!std::isfinite(a.x) || !std::isfinite(a.y) || std::abs(a.x) > 1e6 ||
                std::abs(a.y) > 1e6 || a == b) {
                return {ErrorCode::INVALID_CONTOUR, "Invalid preview contour point."};
            }

            const auto u = a - reference;
            const auto v = b - reference;
            area += u.x * v.y - u.y * v.x;
            heights.push_back(a.y);
            if (a.y != b.y) {
                edges.push_back(a.y < b.y ? SweepEdge{a, b} : SweepEdge{b, a});
            }
            // Source rings run with material on their left, including the walls of holes.
            const auto normal = glm::normalize(glm::dvec2(b.y - a.y, a.x - b.x));
            if (!AddQuad(
                    {glm::dvec3(a, lowZ),
                     glm::dvec3(b, lowZ),
                     glm::dvec3(b, highZ),
                     glm::dvec3(a, highZ)},
                    glm::vec3(normal, 0.0f),
                    options.triangle_limit_,
                    mesh)) {
                return {ErrorCode::RESOURCE_LIMIT, "Preview triangle budget exceeded."};
            }
        }
        if (!(contour.hole_ ? area < 0.0 : area > 0.0)) {
            return {
                ErrorCode::INVALID_CONTOUR, "Preview ring is degenerate or incorrectly oriented."};
        }
    }

    // Between consecutive vertex heights, the crossing order is constant for disjoint rings.
    std::sort(heights.begin(), heights.end());
    heights.erase(std::unique(heights.begin(), heights.end()), heights.end());
    std::sort(edges.begin(), edges.end(), [](const auto& a, const auto& b) {
        return a.low_.y < b.low_.y;
    });
    std::size_t                   cursor = 0;
    std::vector<const SweepEdge*> active;
    for (std::size_t i = 1; i < heights.size(); ++i) {
        if (options.stop_.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled while tessellating preview caps."};
        }
        const double low    = heights[i - 1];
        const double high   = heights[i];
        const double middle = std::midpoint(low, high);
        std::erase_if(active, [&](const SweepEdge* edge) { return edge->high_.y <= low; });
        while (cursor < edges.size() && edges[cursor].low_.y <= low) {
            active.push_back(&edges[cursor++]);
        }
        std::sort(active.begin(), active.end(), [&](const SweepEdge* a, const SweepEdge* b) {
            return XAt(*a, middle) < XAt(*b, middle);
        });
        if (active.size() % 2 != 0) {
            return {ErrorCode::INVALID_CONTOUR, "Preview cap has an odd number of crossings."};
        }

        // Even-odd pairs cover material and leave holes untouched.
        for (std::size_t j = 0; j < active.size(); j += 2) {
            const double leftLow   = XAt(*active[j], low);
            const double rightLow  = XAt(*active[j + 1], low);
            const double leftHigh  = XAt(*active[j], high);
            const double rightHigh = XAt(*active[j + 1], high);
            if (leftLow > rightLow + 1e-8 || leftHigh > rightHigh + 1e-8) {
                return {ErrorCode::INVALID_CONTOUR, "Crossing rings in preview cap."};
            }

            if (!AddQuad(
                    {glm::dvec3(leftLow, low, highZ),
                     glm::dvec3(rightLow, low, highZ),
                     glm::dvec3(rightHigh, high, highZ),
                     glm::dvec3(leftHigh, high, highZ)},
                    {0.0f, 0.0f, 1.0f},
                    options.triangle_limit_,
                    mesh) ||
                !AddQuad(
                    {glm::dvec3(leftLow, low, lowZ),
                     glm::dvec3(leftHigh, high, lowZ),
                     glm::dvec3(rightHigh, high, lowZ),
                     glm::dvec3(rightLow, low, lowZ)},
                    {0.0f, 0.0f, -1.0f},
                    options.triangle_limit_,
                    mesh)) {
                return {ErrorCode::RESOURCE_LIMIT, "Preview triangle budget exceeded."};
            }
        }
    }
    return {};
}

/**
 * @brief Builds a selected range of layered meshes for display without reslicing.
 * @param layers Existing layer contours in print order.
 * @param options Window, cancellation, and triangle budget.
 * @param support Select support strokes instead of model contours.
 * @return Indexed triangles on success, or a structured error.
 */
PreviewResult
ExtractMesh(std::span<const Layer> layers, const PreviewOptions& options, bool support) noexcept {
    try {
        if (options.first_layer_ > layers.size() || options.triangle_limit_ == 0 ||
            options.triangle_limit_ > std::numeric_limits<std::uint32_t>::max() / 4u) {
            return SliceError{
                ErrorCode::INVALID_OPTIONS, "Invalid preview range or triangle budget."};
        }
        if (options.stop_.stop_requested()) {
            return SliceError{ErrorCode::CANCELLED, "Cancelled before preview tessellation."};
        }

        PreviewMesh mesh;
        const auto  count = std::min(options.layer_count_, layers.size() - options.first_layer_);
        mesh.layers_.reserve(count);
        for (std::size_t i = options.first_layer_; i < options.first_layer_ + count; ++i) {
            const auto first  = mesh.indices_.size();
            const auto& layer  = layers[i];
            if (options.stop_.stop_requested()) {
                return SliceError{ErrorCode::CANCELLED, "Cancelled during layer extraction.", i};
            }
            if (!(layer.bottom_z_ >= 0.0 && layer.top_z_ > layer.bottom_z_ &&
                  layer.top_z_ <= 2e6)) {
                return SliceError{ErrorCode::INVALID_CONTOUR, "Invalid preview layer height.", i};
            }
            auto status = support ? Detail::AppendSupportStrokes(layer, options, mesh)
                                  : BuildSlab(layer, options, mesh);
            if (status.code_ != ErrorCode::NONE) {
                status.index_ = i;
                return status;
            }
            mesh.layers_.push_back({i, first, mesh.indices_.size() - first});
        }
        return mesh;
    } catch (const std::bad_alloc&) {
        return SliceError{ErrorCode::RESOURCE_LIMIT, "Unable to allocate the preview mesh."};
    } catch (const std::length_error&) {
        return SliceError{ErrorCode::RESOURCE_LIMIT, "Preview mesh exceeds container capacity."};
    } catch (...) {
        return SliceError{ErrorCode::INTERNAL_ERROR, "Unable to tessellate the preview mesh."};
    }
}
}

/**
 * @brief Extracts model section slabs with outward caps and sides.
 * @param layers Sliced deposition intervals.
 * @param options Layer selection and output limits.
 * @return Model geometry or a structured error.
 */
PreviewResult BuildPreviewMesh(
    std::span<const Layer> layers,
    const PreviewOptions&  options) noexcept {
    return ExtractMesh(layers, options, false);
}

/**
 * @brief Extracts the footprints of the depositing support moves.
 * @param layers Sliced deposition intervals.
 * @param options Layer selection and output limits.
 * @return Support geometry or a structured error.
 */
PreviewResult BuildSupportMesh(
    std::span<const Layer> layers,
    const PreviewOptions&  options) noexcept {
    return ExtractMesh(layers, options, true);
}
}
