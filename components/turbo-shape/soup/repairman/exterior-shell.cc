/**
 * @file exterior-shell.cc
 * @brief Marks intersected octree leaves and floods only exterior-connected empty space.
 */

#include "exterior-shell.h"

#include "boolean/shell-topology.h"

#include <algorithm>
#include <array>
#include <bitset>
#include <numeric>

namespace XOS::TS::Detail {
namespace {
using Vec      = glm::dvec3;
using Cell     = glm::ivec3;
using Triangle = TriangleProjector::Triangle;

/**
 * @brief Number of octree refinement levels.
 */
constexpr int kDepth = 4;

/**
 * @brief Width.
 */
constexpr int kWidth = 1 << kDepth;

/**
 * @brief Cells.
 */
constexpr int kCells = kWidth * kWidth * kWidth;

/**
 * @brief Side.
 */
constexpr int kSide = kWidth + 1;

/**
 * @brief Unit vectors in coordinate order.
 */
constexpr std::array<Cell, 3> kBasis{Cell(1, 0, 0), Cell(0, 1, 0), Cell(0, 0, 1)};

/**
 * @brief Computes the code result for polygon soup.
 * @param p Sample or position in model space.
 * @param stride Stride.
 * @return Computed int.
 */
int Code(Cell p, int stride = kWidth) {
    return (p.x * stride + p.y) * stride + p.z;
}

/**
 * @brief Separates an axis-aligned cube and a triangle using face and edge cross axes.
 * @param triangle Triangle under consideration.
 * @param center Center in model coordinates.
 * @param radius Radius in model units.
 * @return True if the requested operation succeeds.
 */
bool Overlaps(const Triangle& triangle, const Vec& center, double radius) {
    const Vec a = triangle[0] - center, b = triangle[1] - center, c = triangle[2] - center;
    auto      separates = [&](Vec axis) {
        const double extent = radius * (std::abs(axis.x) + std::abs(axis.y) + std::abs(axis.z));
        const double u = glm::dot(axis, a), v = glm::dot(axis, b), w = glm::dot(axis, c);
        return std::min({u, v, w}) > extent || std::max({u, v, w}) < -extent;
    };
    if (separates(glm::cross(b - a, c - a))) {
        return false;
    }

    for (Vec axis : kBasis) {
        if (separates(axis) || separates(glm::cross(axis, b - a)) ||
            separates(glm::cross(axis, c - b)) || separates(glm::cross(axis, a - c))) {
            return false;
        }
    }

    return true;
}

/**
 * @brief Descends only overlapping octants, using a compact bit per depth-four leaf.
 * @param triangle Triangle under consideration.
 * @param start Initial position or index.
 * @param width Width in model units.
 * @param occupied Occupied.
 */
void Mark(const Triangle& triangle, Cell start, int width, std::bitset<kCells>& occupied) {
    const double radius = width * 0.5;
    if (!Overlaps(triangle, Vec(start) + radius, radius)) {
        return;
    }
    if (width == 1) {
        occupied.set(Code(start));
        return;
    }

    for (int i = 0; i < 8; ++i) {
        const Cell offset(i & 1, (i >> 1) & 1, (i >> 2) & 1);
        Mark(triangle, start + offset * (width / 2), width / 2, occupied);
    }
}

/**
 * @brief Floods empty cells reachable from the outside of the grid.
 * @param occupied Occupied.
 * @return Exterior.
 */
std::bitset<kCells> Exterior(const std::bitset<kCells>& occupied) {
    std::bitset<kCells> outside;
    std::vector<Cell>   wave{Cell(0)};
    outside.set(0);
    for (size_t i = 0; i < wave.size(); ++i) {
        const Cell current = wave[i];
        for (Cell axis : kBasis) {
            for (auto q : {current - axis, current + axis}) {
                if (glm::any(glm::lessThan(q, Cell(0))) ||
                    glm::any(glm::greaterThanEqual(q, Cell(kWidth)))) {
                    continue;
                }
                const auto id = Code(q);
                if (!outside[id] && !occupied[id]) {
                    outside.set(id);
                    wave.push_back(q);
                }
            }
        }
    }

    return outside;
}
}

/**
 * @brief Builds the exposed boundary of the occupied octree leaves.
 * @param source Source geometry or buffer.
 * @return Exterior shell.
 */
Boundary ExteriorShell(const TriangleProjector& source) {
    const auto& box     = source.Extents();
    const Vec   lengths = glm::max(box.high_ - box.low_, Vec(1e-3));

    /*
     * The slightly asymmetric bounds keep source faces off lattice planes.
     */
    const auto origin = box.low_ - lengths * Vec(0.1953725, 0.1975733, 0.1957376);
    const auto step =
        (box.high_ + lengths * Vec(0.1947674, 0.1936563, 0.1958437) - origin) / double(kWidth);
    std::bitset<kCells> occupied;
    for (size_t i = 0; i < source.Count(); ++i) {
        auto triangle = source.Face(i);
        for (auto& point : triangle) {
            point = (point - origin) / step;
        }
        Mark(triangle, Cell(0), kWidth, occupied);
    }
    const auto                             outside = Exterior(occupied);
    Boundary                               shell;
    std::array<int, kSide * kSide * kSide> vertices;
    vertices.fill(-1);
    auto corner = [&](Cell p) {
        auto& index = vertices[Code(p, kSide)];
        if (index < 0) {
            index = static_cast<int>(shell.points_.size());
            shell.points_.push_back(origin + step * Vec(p));
        }

        return index;
    };
    for (int id = 0; id < kCells; ++id) {
        if (!occupied[id]) {
            continue;
        }
        const Cell p(id / (kWidth * kWidth), id / kWidth % kWidth, id % kWidth);
        for (int d = 0; d < 3; ++d) {
            const auto axis = kBasis[d], u = kBasis[(d + 1) % 3], v = kBasis[(d + 2) % 3];
            for (int sign : {-1, 1}) {
                if (!outside[Code(p + sign * axis)]) {
                    continue;
                }
                const Cell base = sign > 0 ? p + axis : p;
                auto       a = corner(base), b = corner(base + u), c = corner(base + u + v),
                     e = corner(base + v);
                if (sign < 0) {
                    std::swap(b, e);
                }
                shell.corners_.insert(shell.corners_.end(), {a, b, c});
                shell.CloseLoop();
                shell.corners_.insert(shell.corners_.end(), {a, c, e});
                shell.CloseLoop();
            }
        }
    }
    CloseShell(shell);
    return shell;
}
}
