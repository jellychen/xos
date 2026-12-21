/**
 * @file extrude.cc
 * @brief Solid contour extrusion with separately textured caps, bevels and swept walls.
 */

#include "extrude.h"
#include "planar-contours.h"
#include "surface.h"
#include "sweep-frame.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <utility>

namespace XOS::Nerion {
namespace {

/**
 * @brief Compute an outward bevel displacement per unit of offset.
 * @param contours Canonical contour loops, with holes running in reverse.
 * @return Miter directions with a bounded corner reach.
 */
[[nodiscard]] std::vector<glm::dvec2> BevelOffsets(const Detail::PlanarContours& contours) {
    const auto&             points = contours.points_;
    std::vector<glm::dvec2> offsets(points.size());
    for (std::size_t loop = 1; loop < contours.starts_.size(); ++loop) {
        const auto first = contours.starts_[loop - 1];
        const auto end   = contours.starts_[loop];
        for (auto i = first; i < end; ++i) {
            const auto       previous = points[i == first ? end - 1 : i - 1];
            const auto       next     = points[i + 1 == end ? first : i + 1];
            const auto       incoming = glm::normalize(points[i] - previous);
            const auto       outgoing = glm::normalize(next - points[i]);
            const glm::dvec2 sum{incoming.y + outgoing.y, -incoming.x - outgoing.x};
            const auto       length = glm::length(sum);
            // Limit a sharp corner's miter so it cannot shoot far beyond the bevel width.
            const auto miter =
                std::max(1 + glm::dot(incoming, outgoing), length / std::numbers::sqrt2);
            offsets[i] = miter > 0 ? sum / miter : glm::dvec2{incoming.y, -incoming.x};
        }
    }
    return offsets;
}

/**
 * @brief Append one side triangle with its flat geometric normal.
 * @param vertices Output position, normal and texture streams.
 * @param indices Output element buffer.
 * @param positions Three corners in outward winding order.
 * @param coordinates UVs corresponding to the three corners.
 */
void AppendWallTriangle(
    std::vector<Vertex>&             vertices,
    std::vector<std::uint32_t>&      indices,
    const std::array<glm::dvec3, 3>& positions,
    const std::array<Vec2, 3>&       coordinates) {
    const auto face   = glm::cross(positions[1] - positions[0], positions[2] - positions[0]);
    const auto length = glm::length(face);
    // Some bevel offsets close a tiny contour edge. Omit that zero-area side triangle.
    if (length > 0) {
        const auto normal = Detail::ToCoordinate(face / length);
        for (std::size_t i = 0; i < positions.size(); ++i) {
            indices.push_back(static_cast<std::uint32_t>(vertices.size()));
            vertices.push_back({Detail::ToCoordinate(positions[i]), coordinates[i], normal});
        }
    }
}

}  // namespace

/**
 * @brief Create a solid with planar caps and walls that follow each exterior or hole contour.
 * @param contour Exterior polygon in XY coordinates.
 * @param options Depth, tessellation, bevel and optional centerline.
 * @param holes Interior contour loops.
 * @return Indexed geometry with independent cap and wall material groups.
 */
static Geometry BuildExtrude(
    std::span<const Vec2>              contour,
    const ExtrudeOptions&              options,
    std::span<const std::vector<Vec2>> holes) {
    const bool swept   = bool(options.path_);
    const bool beveled = !swept && options.bevel_enabled_ && options.bevel_segments_ != 0;
    if (options.steps_ == 0 || (!swept && !Detail::Positive(options.depth_)) ||
        (beveled &&
         (!Detail::Positive(options.bevel_thickness_) || !(options.bevel_size_ >= 0) ||
          !std::isfinite(options.bevel_size_) || !std::isfinite(options.bevel_offset_)))) {
        throw std::invalid_argument("Extrusion depth, bevel or segment counts are invalid");
    }

    const auto polygon      = Detail::LoadContours(contour, holes);
    const auto caps         = Detail::TriangulateContours(polygon);
    const auto ringSize     = polygon.points_.size();
    const auto bevelBands   = beveled ? options.bevel_segments_ : 0;
    const auto bands        = std::uint64_t{options.steps_} + 2 * std::uint64_t{bevelBands};
    const auto wallElements = Detail::CheckedElements(ringSize, bands, 6);
    const auto capacity = Detail::CheckedElements(std::uint64_t{wallElements} + 2 * caps.size(), 1);
    const auto offsets  = beveled ? BevelOffsets(polygon) : std::vector<glm::dvec2>{};
    const auto frames   = swept ? Detail::BuildSweepFrames(options.path_, options.steps_, false)
                                : std::vector<Detail::SweepFrame>{};

    // Precompute each ring once. Cap and side vertices share these exact positions.
    std::vector<glm::dvec3> rings;
    rings.reserve(Detail::CheckedElements(ringSize, bands + 1));
    for (std::uint64_t row = 0; row <= bands; ++row) {
        double depth = 0;
        double inset = 0;
        if (!swept) {
            // Rounded bevel sections grow out from the flat caps into a constant-width wall.
            if (row < bevelBands || row > bevelBands + std::uint64_t{options.steps_}) {
                const bool front    = row < bevelBands;
                const auto distance = front ? row : bands - row;
                const auto angle    = (std::numbers::pi / 2) * double(distance) / bevelBands;
                inset               = options.bevel_offset_ + options.bevel_size_ * std::sin(angle);
                const auto extension = options.bevel_thickness_ * std::cos(angle);
                depth                = front ? -extension : options.depth_ + extension;
            } else {
                depth = options.depth_ * (double(row - bevelBands) / options.steps_);
                inset = double(options.bevel_offset_) + options.bevel_size_;
            }
        }
        for (std::size_t i = 0; i < ringSize; ++i) {
            const auto point = polygon.points_[i];
            if (swept) {
                const auto& frame = frames[row];
                rings.push_back(
                    frame.center_ + point.x * frame.normal_ + point.y * frame.binormal_);
            } else {
                const auto p = beveled ? point + inset * offsets[i] : point;
                rings.push_back({p, depth});
            }
        }
    }

    std::vector<Vertex>        vertices;
    std::vector<std::uint32_t> indices;
    vertices.reserve(wallElements + 2 * ringSize);
    indices.reserve(capacity);
    const auto capSize = static_cast<std::uint32_t>(ringSize);
    for (unsigned end = 0; end < 2; ++end) {
        const auto* ring   = rings.data() + (end != 0 ? bands * ringSize : 0);
        const auto  normal = swept ? (end != 0 ? frames.back().tangent_ : -frames.front().tangent_)
                                   : glm::dvec3{0, 0, end != 0 ? 1 : -1};
        for (std::size_t i = 0; i < ringSize; ++i) {
            const auto p = swept ? polygon.points_[i] : glm::dvec2{ring[i]};
            vertices.push_back(
                {Detail::ToCoordinate(ring[i]),
                 Detail::Uv(p.x, 1 - p.y),
                 Detail::ToCoordinate(normal)});
        }
        // Face the two cap buffers in opposite directions.
        const auto base = end * capSize;
        for (std::size_t i = 0; i < caps.size(); i += 3) {
            indices.insert(
                indices.end(),
                {base + caps[i],
                 base + caps[i + (end != 0 ? 1 : 2)],
                 base + caps[i + (end != 0 ? 2 : 1)]});
        }
    }
    const auto capElements = static_cast<std::uint32_t>(indices.size());

    for (std::size_t loop = 1; loop < polygon.starts_.size(); ++loop) {
        const auto first    = polygon.starts_[loop - 1];
        const auto end      = polygon.starts_[loop];
        double     traveled = 0;
        for (auto i = first; i < end; ++i) {
            const auto next     = i + 1 == end ? first : i + 1;
            const auto edge     = polygon.points_[next] - polygon.points_[i];
            const auto distance = glm::length(edge);
            for (std::uint64_t row = 0; row < bands; ++row) {
                const auto offset = row * ringSize;
                const auto a      = rings[offset + i];
                const auto b      = rings[offset + next];
                const auto c      = rings[offset + ringSize + next];
                const auto d      = rings[offset + ringSize + i];
                // Straight walls use world-local distance in the dominant planar direction.
                // Swept walls instead unwrap across the contour and along normalized path length.
                const bool x  = std::abs(edge.x) >= std::abs(edge.y);
                const auto uv = [&](glm::dvec3 p, bool second, std::uint64_t section) {
                    if (swept) {
                        return Detail::Uv(
                            traveled + (second ? distance : 0), double(section) / bands);
                    }
                    return Detail::Uv(x ? p.x : p.y, p.z);
                };
                const auto uvA = uv(a, false, row);
                const auto uvB = uv(b, true, row);
                const auto uvC = uv(c, true, row + 1);
                const auto uvD = uv(d, false, row + 1);
                AppendWallTriangle(vertices, indices, {a, b, d}, {uvA, uvB, uvD});
                AppendWallTriangle(vertices, indices, {b, c, d}, {uvB, uvC, uvD});
            }
            traveled += distance;
        }
    }

    auto result = Geometry(std::move(vertices), std::move(indices));
    result.AddGroup(0, capElements, 0);
    result.AddGroup(capElements, result.DrawElementCount() - capElements, 1);
    return result;
}

/**
 * @brief Extrude the default one-unit square with the default bevel and depth.
 * @return Indexed mesh with caps and walls in separate material groups.
 */
static Geometry BuildExtrude() {
    constexpr std::array<Vec2, 4> kContour{
        {{0.5f, 0.5f}, {-0.5f, 0.5f}, {-0.5f, -0.5f}, {0.5f, -0.5f}}
    };
    return BuildExtrude(kContour, {}, {});
}

/**
 * @brief Create a solid with planar caps and walls that follow each exterior or hole contour.
 * @param contour Exterior polygon in XY coordinates.
 * @param options Depth, tessellation, bevel and optional centerline.
 * @param holes Interior contour loops.
 */
ExtrudeGeometry::ExtrudeGeometry(
    std::span<const Vec2>              contour,
    const ExtrudeOptions&              options,
    std::span<const std::vector<Vec2>> holes)
    : Geometry(BuildExtrude(contour, options, holes)) {
}

/**
 * @brief Create a solid with planar caps and walls that follow each exterior or hole contour.
 * @param contour Exterior polygon in XY coordinates.
 * @param options Depth, tessellation, bevel and optional centerline.
 * @param holes Interior contour loops.
 * @return Indexed geometry with independent cap and wall material groups.
 */
std::shared_ptr<const Geometry> Geometry::Extrude(
    std::span<const Vec2>              contour,
    const ExtrudeOptions&              options,
    std::span<const std::vector<Vec2>> holes) {
    return std::make_shared<const ExtrudeGeometry>(contour, options, holes);
}

/**
 * @brief Extrude the default one-unit square with the default bevel and depth.
 */
ExtrudeGeometry::ExtrudeGeometry() : Geometry(BuildExtrude()) {
}

/**
 * @brief Extrude the default one-unit square with the default bevel and depth.
 * @return Indexed mesh with caps and walls in separate material groups.
 */
std::shared_ptr<const Geometry> Geometry::Extrude() {
    return std::make_shared<const ExtrudeGeometry>();
}

}  // namespace XOS::Nerion
