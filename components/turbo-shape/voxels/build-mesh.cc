/**
 * @file build-mesh.cc
 * @brief Extracts a dual polygon mesh from crossings of the sparse signed field.
 */

#include "build-mesh.h"

#include "distance-grid.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS {
namespace {

using Detail::Lattice;
using Vec = glm::dvec3;

/**
 * @brief Axes.
 */
constexpr std::array<Lattice, 3> kAxes{Lattice(1, 0, 0), Lattice(0, 1, 0), Lattice(0, 0, 1)};

/**
 * @brief Cell hash for level sets.
 */
struct CellHash {
    /**
     * @brief Applies the object to the supplied arguments.
     * @param p Sample or position in model space.
     * @return Value produced by the operation.
     */
    size_t operator()(const Lattice& p) const noexcept {
        return uint64_t(p.x) * 0x9e3779b185ebca87ULL ^ uint64_t(p.y) * 0xc2b2ae3d27d4eb4fULL ^
               uint64_t(p.z) * 0x165667b19e3779f9ULL;
    }
};

/**
 * @brief Accumulates one intersection centroid per incident cell and connects the dual quads.
 */
class SurfaceNet final {
public:

    /**
     * @brief Computes the oriented cross product.
     * @param p Sample or position in model space.
     * @param axis Axis used for the operation.
     * @param fraction Fraction.
     * @param reverse Flag controlling reverse.
     */
    void Cross(Lattice p, size_t axis, double fraction, bool reverse) {
        const auto u = kAxes[(axis + 1) % 3], v = kAxes[(axis + 2) % 3];
        const Vec  hit    = Vec(kAxes[axis]) * fraction;
        auto&      face   = faces_.emplace_back();
        size_t     corner = 0;
        for (const auto& cell : {p - u - v, p - v, p, p - u}) {
            auto [it, added] = cells_.try_emplace(cell, static_cast<int>(sums_.size()));
            if (added) {
                sums_.emplace_back(0);
                counts_.push_back(0);
            }
            const int id = it->second;
            sums_[id] += Vec(p - cell) + hit;
            ++counts_[id];
            face[corner++] = id;
        }
        if (reverse) {
            std::swap(face[1], face[3]);
        }
        const auto shift = (axis == 2) == reverse ? 1 : 2;
        std::rotate(face.begin(), face.begin() + shift, face.end());
    }

    /**
     * @brief Performs the publish step for level sets.
     * @param adapter Adapter.
     * @param spacing Spacing.
     */
    void Publish(VoxelsMeshAdapter& adapter, float spacing) {
        adapter.ReserveVertices(sums_.size());
        adapter.ReserveFaces(faces_.size());
        for (const auto& [cell, id] : cells_) {
            sums_[id] = (Vec(cell) + sums_[id] * (1.0 / counts_[id])) * double(spacing);
        }

        for (const auto& p : sums_) {
            adapter.NewVertex(float(p.x), float(p.y), float(p.z));
        }

        for (const auto& face : faces_) {
            adapter.NewFace(face[0], face[1], face[2], face[3]);
        }
    }

private:

    /**
     * @brief Cells.
     */
    std::unordered_map<Lattice, int, CellHash> cells_;

    /**
     * @brief Sums in storage order.
     */
    std::vector<Vec> sums_;

    /**
     * @brief Counts in storage order.
     */
    std::vector<unsigned> counts_;

    /**
     * @brief Polygon data in face order.
     */
    std::vector<std::array<int, 4>> faces_;
};
}

/**
 * @brief Builds the voxels build mesh from the current inputs.
 * @param voxels Sparse voxel grid.
 * @param adapter Adapter.
 * @param isovalue Scalar level of the extracted surface.
 * @return True on success, false if the input or operation is invalid.
 */
bool VoxelsBuildMesh::Build(Voxels* voxels, VoxelsMeshAdapter* adapter, double isovalue) {
    if (!voxels || voxels->Empty() || !adapter || !std::isfinite(isovalue)) {
        return false;
    }
    const auto& grid = *voxels->grid_;
    SurfaceNet  net;
    grid.VisitNeighbors([&](const Lattice& p, float value, const auto& neighbors) {
        const bool inside = value < isovalue;
        for (size_t i = 0; i < 3; ++i) {
            const auto   axis = kAxes[i];
            const double high = neighbors[2 * i].first;
            if ((high < isovalue) != inside) {
                net.Cross(p, i, (isovalue - value) / (high - value), !inside);
            }
            const double low = neighbors[2 * i + 1].first;
            if ((low < isovalue) != inside && !neighbors[2 * i + 1].second) {
                net.Cross(p - axis, i, (isovalue - low) / (value - low), inside);
            }
        }
    });
    net.Publish(*adapter, grid.Spacing());
    return true;
}

/**
 * @brief Interpolate the same scalar samples on conforming tetrahedra.
 * @details Distinct sheets in a cell retain independent vertices. Every shared face uses
 * the same diagonal, and each lattice edge owns one vertex across all incident tetrahedra.
 * Only cubes touching a sign-changing edge are stored, including in long empty columns.
 */
bool VoxelsBuildMesh::BuildTriangles(const Voxels* voxels, VoxelsMeshAdapter* adapter) {
    if (!voxels || voxels->Empty() || !adapter) {
        return false;
    }
    const auto&                           grid = *voxels->grid_;
    std::unordered_set<Lattice, CellHash> cells;
    grid.VisitNeighbors([&](Lattice p, float value, const auto& neighbors) {
        for (int axis = 0; axis < 3; ++axis) {
            const auto u = kAxes[(axis + 1) % 3], v = kAxes[(axis + 2) % 3];
            for (int side = 0; side < 2; ++side) {
                const auto [sample, active] = neighbors[2 * axis + side];
                if ((side && active) || (value < 0) == (sample < 0)) {
                    continue;
                }
                const auto start = side ? p - kAxes[axis] : p;
                for (auto q : {start, start - u, start - v, start - u - v}) {
                    cells.insert(q);
                }
            }
        }
    });
    if (cells.empty() || cells.size() > size_t(std::numeric_limits<int>::max()) / 19) {
        return false;
    }
    constexpr std::array<Lattice, 8> corners{
        Lattice(0, 0, 0),
        Lattice(1, 0, 0),
        Lattice(0, 1, 0),
        Lattice(1, 1, 0),
        Lattice(0, 0, 1),
        Lattice(1, 0, 1),
        Lattice(0, 1, 1),
        Lattice(1, 1, 1)};
    constexpr int                                             fan[] = {1, 3, 2, 6, 4, 5, 1};
    std::unordered_map<Lattice, std::array<int, 7>, CellHash> cache;
    cache.reserve(cells.size());
    std::vector<Vec>                points;
    std::vector<std::array<int, 3>> faces;
    for (const auto& p : cells) {
        std::array<float, 8> sample;
        for (int i = 0; i < 8; ++i) {
            sample[i] = grid.At(p + corners[i]);
        }
        const auto vertex = [&](int a, int b) {
            if (a > b) {
                std::swap(a, b);
            }
            // In this split every edge joins comparable binary corner masks.
            const auto start = p + corners[a];
            auto&      id    = cache[start][(a ^ b) - 1];
            if (id == 0) {
                // Keep distinct edge crossings separate even for a zero at a lattice point.
                const double f =
                    std::clamp(double(sample[a]) / (double(sample[a]) - sample[b]), .01, .99);
                points.push_back(
                    (Vec(start) + f * Vec(corners[b] - corners[a])) * double(grid.Spacing()));
                id = int(points.size());
            }
            return id - 1;
        };
        for (int i = 0; i < 6; ++i) {
            int inside[4], outside[4];
            int n = 0, m = 0;
            for (int corner : {0, fan[i], fan[i + 1], 7}) {
                if (sample[corner] < 0) {
                    inside[n++] = corner;
                } else {
                    outside[m++] = corner;
                }
            }
            if (!n || !m) {
                continue;
            }
            const Vec  outward  = Vec(corners[outside[0]] - corners[inside[0]]);
            const auto triangle = [&](int a, int b, int c) {
                const auto normal = glm::cross(points[b] - points[a], points[c] - points[a]);
                if (glm::dot(normal, outward) < 0) {
                    std::swap(b, c);
                }
                faces.push_back({a, b, c});
            };
            if (n == 2) {
                const int a = vertex(inside[0], outside[0]);
                const int b = vertex(inside[0], outside[1]);
                const int c = vertex(inside[1], outside[1]);
                const int d = vertex(inside[1], outside[0]);
                triangle(a, b, c);
                triangle(a, c, d);
            } else {
                const int   lone   = n == 1 ? inside[0] : outside[0];
                const auto* others = n == 1 ? outside : inside;
                const int   a      = vertex(lone, others[0]);
                const int   b      = vertex(lone, others[1]);
                const int   c      = vertex(lone, others[2]);
                triangle(a, b, c);
            }
        }
    }
    adapter->ReserveVertices(points.size());
    adapter->ReserveFaces(faces.size());
    for (auto p : points) {
        adapter->NewVertex(float(p.x), float(p.y), float(p.z));
    }
    for (const auto& face : faces) {
        adapter->NewFace(face[0], face[1], face[2]);
    }
    return !faces.empty();
}
}
