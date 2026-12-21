/**
 * @file triangle-edges.cc
 * @brief Extract unique wireframe edges or normal-angle creases from a triangle mesh.
 */

#include "edges.h"
#include "wireframe.h"
#include "surface.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <optional>
#include <unordered_map>
#include <utility>

namespace XOS::Nerion {
namespace {

/**
 * @brief Lookup key for vertices that coincide across seams and material groups.
 */
using Corner = std::array<double, 3>;

/**
 * @brief Hash coordinates in their component order.
 */
struct CornerHash {
    /**
     * @brief Combine coordinate hashes without quantizing their representable range.
     * @param corner Position after optional rounding.
     * @return Hash used to assign a unique corner ID.
     */
    std::size_t operator()(const Corner& corner) const noexcept {
        std::size_t hash = 0;
        for (const auto value : corner) {
            hash ^= std::hash<double>{}(value) + 0x9e3779b9u + (hash << 6) + (hash >> 2);
        }
        return hash;
    }
};

/**
 * @brief Record the first triangle adjacent to an edge and its output classification.
 */
class Edge {
public:

    /**
     * @brief First incident unit normal before comparing opposite faces.
     */
    glm::dvec3 normal_;

    /**
     * @brief Number of faces encountering the edge in the active triangle set.
     */
    unsigned incidence_{1};

    /**
     * @brief Mark a crease when incident normals exceed the user angle.
     */
    bool crease_{false};

    /**
     * @brief Whether the emitting face traverses this edge opposite the sorted key.
     */
    bool reversed_{false};
};

/**
 * @brief Build line segments from the source triangle topology and positions.
 * @param geometry Triangle source. Vertex order is used when connectivity is absent.
 * @param threshold Cosine of the minimum crease angle, or empty to include every edge.
 * @return Unique native line segments with indexed vertices.
 */
[[nodiscard]] Geometry Extract(const Geometry& geometry, std::optional<double> threshold) {
    if (geometry.Topology() != PrimitiveTopology::TRIANGLES) {
        throw std::invalid_argument("Edges and wireframes require triangle geometry");
    }
    const auto source   = geometry.Vertices();
    const auto order    = geometry.Indices();
    const auto elements = order.empty() ? source.size() : order.size();
    std::unordered_map<Corner, std::uint32_t, CornerHash> weld;
    std::vector<Vertex>                                   vertices;
    std::vector<std::uint32_t>                            corners;
    corners.reserve(source.size());

    for (const auto& vertex : source) {
        const auto p = Detail::ToDouble(vertex.position_);
        (void)Detail::ToCoordinate(p);
        const auto roundCoordinate = [threshold](double coordinate) {
            // Creases use the reference's four-decimal weld. Wireframes use exact coordinates.
            return threshold ? std::floor(coordinate * 10000 + 0.5) : coordinate;
        };
        const Corner key{roundCoordinate(p.x), roundCoordinate(p.y), roundCoordinate(p.z)};
        const auto [it, inserted] =
            weld.try_emplace(key, static_cast<std::uint32_t>(vertices.size()));
        if (inserted) {
            vertices.push_back({vertex.position_});
        }
        corners.push_back(it->second);
    }

    std::unordered_map<std::uint64_t, Edge> edges;
    /*
     * Only the lookup key is undirected. Native line rasterizers may exclude
     * the terminal endpoint, so reversing a segment changes blended corners.
     * Keep the first face's winding for wireframes and unpaired boundaries.
     */
    std::vector<std::uint64_t> edgeOrder;
    for (std::size_t first = 0; first < elements; first += 3) {
        const auto index = [&](std::size_t offset) {
            return order.empty() ? first + offset : order[first + offset];
        };
        const std::array ids{corners[index(0)], corners[index(1)], corners[index(2)]};
        if (ids[0] == ids[1] || ids[1] == ids[2] || ids[2] == ids[0]) {
            continue;
        }
        glm::dvec3 normal{};
        if (threshold) {
            const auto a    = Detail::ToDouble(source[index(0)].position_);
            const auto b    = Detail::ToDouble(source[index(1)].position_);
            const auto c    = Detail::ToDouble(source[index(2)].position_);
            const auto face = glm::cross(b - a, c - a);
            if (glm::dot(face, face) == 0) {
                continue;
            }
            normal = glm::normalize(face);
        }
        for (unsigned edge = 0; edge < 3; ++edge) {
            const auto [a, b]         = std::minmax(ids[edge], ids[(edge + 1) % 3]);
            const auto key            = (std::uint64_t{a} << 32) | b;
            const auto [it, inserted] = edges.try_emplace(key, Edge{normal});
            if (inserted) {
                it->second.reversed_ = ids[edge] != a;
                edgeOrder.push_back(key);
            } else if (threshold) {
                ++it->second.incidence_;
                /*
                 * A crease becomes drawable when the second face meets the
                 * angle criterion. Use that face's direction just once.
                 */
                if (!it->second.crease_ && glm::dot(normal, it->second.normal_) <= *threshold) {
                    it->second.crease_   = true;
                    it->second.reversed_ = ids[edge] != a;
                }
            }
        }
    }

    std::vector<std::uint32_t> lines;
    for (const auto key : edgeOrder) {
        const auto& edge = edges.at(key);
        if (!threshold || edge.incidence_ == 1 || edge.crease_) {
            const auto a = static_cast<std::uint32_t>(key >> 32);
            const auto b = static_cast<std::uint32_t>(key);
            lines.push_back(edge.reversed_ ? b : a);
            lines.push_back(edge.reversed_ ? a : b);
        }
    }
    // Drop hidden vertices when all candidate edges fall below the crease threshold.
    if (lines.empty()) {
        vertices.clear();
    }
    return Geometry(PrimitiveTopology::LINE_SEGMENTS, std::move(vertices), std::move(lines));
}

}  // namespace

/**
 * @brief Extract mesh boundaries and angles at or above a specified threshold.
 * @param geometry Indexed or unindexed source triangles.
 * @param thresholdAngle Minimum angle in degrees within [0, 180].
 * @return Shareable native line geometry.
 */
static Geometry BuildEdges(const Geometry& geometry, float thresholdAngle) {
    if (!(thresholdAngle >= 0 && thresholdAngle <= 180)) {
        throw std::invalid_argument("Edge threshold must be between zero and 180 degrees");
    }
    return Extract(geometry, std::cos(thresholdAngle * std::numbers::pi / 180.0));
}

/**
 * @brief Extract one segment per unique triangle edge, even across a UV seam.
 * @param geometry Indexed or unindexed source triangles.
 * @return Shareable native line geometry.
 */
static Geometry BuildWireframe(const Geometry& geometry) {
    return Extract(geometry, std::nullopt);
}

/**
 * @brief Extract mesh boundaries and angles at or above a specified threshold.
 * @param geometry Indexed or unindexed source triangles.
 * @param thresholdAngle Minimum angle in degrees within [0, 180].
 */
EdgesGeometry::EdgesGeometry(const Geometry& geometry, float thresholdAngle)
    : Geometry(BuildEdges(geometry, thresholdAngle)) {
}

/**
 * @brief Extract mesh boundaries and angles at or above a specified threshold.
 * @param geometry Indexed or unindexed source triangles.
 * @param thresholdAngle Minimum angle in degrees within [0, 180].
 * @return Shareable native line geometry.
 */
std::shared_ptr<const Geometry> Geometry::Edges(const Geometry& geometry, float thresholdAngle) {
    return std::make_shared<const EdgesGeometry>(geometry, thresholdAngle);
}

/**
 * @brief Extract one segment per unique triangle edge, even across a UV seam.
 * @param geometry Indexed or unindexed source triangles.
 */
WireframeGeometry::WireframeGeometry(const Geometry& geometry)
    : Geometry(BuildWireframe(geometry)) {
}

/**
 * @brief Extract one segment per unique triangle edge, even across a UV seam.
 * @param geometry Indexed or unindexed source triangles.
 * @return Shareable native line geometry.
 */
std::shared_ptr<const Geometry> Geometry::Wireframe(const Geometry& geometry) {
    return std::make_shared<const WireframeGeometry>(geometry);
}

}  // namespace XOS::Nerion
