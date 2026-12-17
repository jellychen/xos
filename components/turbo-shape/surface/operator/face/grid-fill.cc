/**
 * @file grid-fill.cc
 * @brief Grid fill for halfedge mesh.
 */

#include "grid-fill.h"

#include "face-edgenet.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>
#include <vector>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Surface::FaceOps {
namespace {

/**
 * @brief Direction epsilon.
 */
constexpr double kDirectionEpsilon = 1.0e-12;

/**
 * @brief Converts the input to vector.
 * @param point Point in model coordinates.
 * @return Vector.
 */
[[nodiscard]] glm::dvec3 ToVector(const Point& point) noexcept {
    return {
        static_cast<double>(point[0]),
        static_cast<double>(point[1]),
        static_cast<double>(point[2])};
}

/**
 * @brief Applies the corner score operation to the current selection.
 * @param positions Positions.
 * @param index Zero-based element index.
 * @return Corner score.
 */
[[nodiscard]] double CornerScore(
    std::span<const glm::dvec3> positions,
    std::size_t                 index) noexcept {
    const std::size_t prior          = (index + positions.size() - 1U) % positions.size();
    const std::size_t next           = (index + 1U) % positions.size();
    glm::dvec3        incoming       = positions[prior] - positions[index];
    glm::dvec3        outgoing       = positions[next] - positions[index];
    const double      incomingLength = glm::length(incoming);
    const double      outgoingLength = glm::length(outgoing);
    if (!std::isfinite(incomingLength) || !std::isfinite(outgoingLength) ||
        incomingLength <= kDirectionEpsilon || outgoingLength <= kDirectionEpsilon) {
        return -std::numeric_limits<double>::infinity();
    }
    incoming /= incomingLength;
    outgoing /= outgoingLength;
    return 1.0 + glm::dot(incoming, outgoing);
}

/**
 * @brief Applies the choose layout operation to the current selection.
 * @param positions Positions.
 * @return Choose layout.
 */
[[nodiscard]] std::array<std::size_t, 3U> ChooseLayout(
    std::span<const glm::dvec3> positions) noexcept {
    const std::size_t           half = positions.size() / 2U;
    std::array<std::size_t, 3U> best{0U, half / 2U, half - half / 2U};
    double                      bestScore     = -std::numeric_limits<double>::infinity();
    std::size_t                 bestImbalance = best[2] - best[1];

    for (std::size_t columns = 1U; columns < half; ++columns) {
        const std::size_t rows      = half - columns;
        const std::size_t imbalance = columns > rows ? columns - rows : rows - columns;
        for (std::size_t offset = 0U; offset < positions.size(); ++offset) {
            const std::size_t corners[] = {
                offset,
                (offset + columns) % positions.size(),
                (offset + columns + rows) % positions.size(),
                (offset + 2U * columns + rows) % positions.size(),
            };
            double score = 0.0;
            for (const std::size_t corner : corners) {
                score += CornerScore(positions, corner);
            }
            if (score > bestScore + kDirectionEpsilon ||
                (std::abs(score - bestScore) <= kDirectionEpsilon && imbalance < bestImbalance)) {
                best          = {offset, columns, rows};
                bestScore     = score;
                bestImbalance = imbalance;
            }
        }
    }

    return best;
}

/**
 * @brief Applies the grid index operation to the current selection.
 * @param column Column.
 * @param row Row.
 * @param width Width in model units.
 * @return Grid index.
 */
[[nodiscard]] std::size_t
GridIndex(std::size_t column, std::size_t row, std::size_t width) noexcept {
    return row * width + column;
}

}

/**
 * @brief Applies the grid fill face operation to the current selection.
 * @param mesh Surface mesh borrowed for the operation.
 * @param face Face to process.
 * @return True if the requested operation succeeds.
 */
bool GridFillFace(Mesh* mesh, Face face) {
    if (mesh == nullptr || !mesh->Available(face)) {
        return false;
    }

    std::vector<Vertex> boundary;
    boundary.reserve(mesh->Valence(face));
    for (const Vertex vertex : mesh->Vertices(face)) {
        boundary.push_back(vertex);
    }
    if (boundary.size() <= 4U || (boundary.size() & 1U) != 0U) {
        return false;
    }

    std::vector<std::uint32_t> ids;
    std::vector<glm::dvec3>    positions;
    ids.reserve(boundary.size());
    positions.reserve(boundary.size());
    for (const Vertex vertex : boundary) {
        ids.push_back(vertex.Index());
        positions.push_back(ToVector(mesh->GetPosition(vertex)));
    }
    std::sort(ids.begin(), ids.end());
    if (std::adjacent_find(ids.begin(), ids.end()) != ids.end()) {
        return false;
    }

    const auto [offset, columns, rows] = ChooseLayout(positions);
    std::rotate(boundary.begin(), boundary.begin() + offset, boundary.end());
    std::rotate(positions.begin(), positions.begin() + offset, positions.end());

    const std::size_t width  = columns + 1U;
    const std::size_t height = rows + 1U;
    if (width > std::numeric_limits<std::size_t>::max() / height ||
        width * height > std::numeric_limits<std::size_t>::max() / 2U) {
        return false;
    }
    std::vector<Vertex>     grid(width * height);
    std::vector<glm::dvec3> gridPositions(width * height);

    for (std::size_t column = 0U; column <= columns; ++column) {
        grid[GridIndex(column, 0U, width)]            = boundary[column];
        gridPositions[GridIndex(column, 0U, width)]   = positions[column];
        const std::size_t top                         = 2U * columns + rows - column;
        grid[GridIndex(column, rows, width)]          = boundary[top];
        gridPositions[GridIndex(column, rows, width)] = positions[top];
    }

    for (std::size_t row = 0U; row <= rows; ++row) {
        const std::size_t right                       = columns + row;
        grid[GridIndex(columns, row, width)]          = boundary[right];
        gridPositions[GridIndex(columns, row, width)] = positions[right];
        const std::size_t left                        = (boundary.size() - row) % boundary.size();
        grid[GridIndex(0U, row, width)]               = boundary[left];
        gridPositions[GridIndex(0U, row, width)]      = positions[left];
    }

    const glm::dvec3 bottomLeft  = gridPositions[GridIndex(0U, 0U, width)];
    const glm::dvec3 bottomRight = gridPositions[GridIndex(columns, 0U, width)];
    const glm::dvec3 topLeft     = gridPositions[GridIndex(0U, rows, width)];
    const glm::dvec3 topRight    = gridPositions[GridIndex(columns, rows, width)];
    for (std::size_t row = 1U; row < rows; ++row) {
        const double     v     = static_cast<double>(row) / static_cast<double>(rows);
        const glm::dvec3 left  = gridPositions[GridIndex(0U, row, width)];
        const glm::dvec3 right = gridPositions[GridIndex(columns, row, width)];
        for (std::size_t column = 1U; column < columns; ++column) {
            const double     u       = static_cast<double>(column) / static_cast<double>(columns);
            const glm::dvec3 bottom  = gridPositions[GridIndex(column, 0U, width)];
            const glm::dvec3 top     = gridPositions[GridIndex(column, rows, width)];
            const glm::dvec3 corners = (1.0 - u) * (1.0 - v) * bottomLeft +
                                       u * (1.0 - v) * bottomRight + (1.0 - u) * v * topLeft +
                                       u * v * topRight;
            const glm::dvec3 point =
                (1.0 - v) * bottom + v * top + (1.0 - u) * left + u * right - corners;
            if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) {
                return false;
            }
            gridPositions[GridIndex(column, row, width)] = point;
        }
    }

    glm::dvec3 normal(0.0);
    double     maximumEdgeLength = 0.0;
    for (std::size_t index = 0U; index < positions.size(); ++index) {
        const glm::dvec3& current = positions[index];
        const glm::dvec3& next    = positions[(index + 1U) % positions.size()];
        normal.x += (current.y - next.y) * (current.z + next.z);
        normal.y += (current.z - next.z) * (current.x + next.x);
        normal.z += (current.x - next.x) * (current.y + next.y);
        maximumEdgeLength = std::max(maximumEdgeLength, glm::length(next - current));
    }
    const double normalLength = glm::length(normal);
    if (!std::isfinite(normalLength) || normalLength <= kDirectionEpsilon ||
        !std::isfinite(maximumEdgeLength) || maximumEdgeLength <= kDirectionEpsilon) {
        return false;
    }
    normal /= normalLength;
    const double areaEpsilon = maximumEdgeLength * maximumEdgeLength * 1.0e-10;
    for (std::size_t row = 0U; row < rows; ++row) {
        for (std::size_t column = 0U; column < columns; ++column) {
            const glm::dvec3& bottomLeftPoint  = gridPositions[GridIndex(column, row, width)];
            const glm::dvec3& bottomRightPoint = gridPositions[GridIndex(column + 1U, row, width)];
            const glm::dvec3& topRightPoint =
                gridPositions[GridIndex(column + 1U, row + 1U, width)];
            const glm::dvec3& topLeftPoint = gridPositions[GridIndex(column, row + 1U, width)];
            const double      firstArea    = glm::dot(
                glm::cross(bottomRightPoint - bottomLeftPoint, topRightPoint - bottomLeftPoint),
                normal);
            const double secondArea = glm::dot(
                glm::cross(topRightPoint - bottomLeftPoint, topLeftPoint - bottomLeftPoint),
                normal);
            if (!std::isfinite(firstArea) || !std::isfinite(secondArea) ||
                firstArea <= areaEpsilon || secondArea <= areaEpsilon) {
                return false;
            }
        }
    }

    for (std::size_t row = 1U; row < rows; ++row) {
        for (std::size_t column = 1U; column < columns; ++column) {
            const glm::dvec3& point             = gridPositions[GridIndex(column, row, width)];
            grid[GridIndex(column, row, width)] = mesh->AddVertex(Point(
                static_cast<float>(point.x),
                static_cast<float>(point.y),
                static_cast<float>(point.z)));
        }
    }

    std::vector<FaceEdgeNetEdge> edges;
    edges.reserve(2U * columns * rows - columns - rows);
    const auto addEdge = [&](Vertex first, Vertex second) {
        if (!mesh->FindHalfedge(first, second).IsValid() &&
            !mesh->FindHalfedge(second, first).IsValid()) {
            edges.push_back(FaceEdgeNetEdge{first, second});
        }
    };
    for (std::size_t row = 0U; row <= rows; ++row) {
        for (std::size_t column = 0U; column < columns; ++column) {
            addEdge(grid[GridIndex(column, row, width)], grid[GridIndex(column + 1U, row, width)]);
        }
    }

    for (std::size_t column = 0U; column <= columns; ++column) {
        for (std::size_t row = 0U; row < rows; ++row) {
            addEdge(grid[GridIndex(column, row, width)], grid[GridIndex(column, row + 1U, width)]);
        }
    }

    return SplitFaceEdgeNet(mesh, face, edges);
}

}
