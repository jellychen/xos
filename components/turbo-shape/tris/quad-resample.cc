/**
 * @file quad-resample.cc
 * @brief Enforces integer side lengths and shares all samples on adjacent patches.
 */

#include "quad-resample.h"

#include "soup/soup-creator.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <unordered_map>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {
namespace {

/**
 * @brief Sentinel for an unassigned index.
 */
constexpr Index kMissing = std::numeric_limits<Index>::max();

/**
 * @brief Records the first directed side, its neighboring patch and the first interior sample.
 */
struct Side {
    /**
     * @brief Edge associated with this record.
     */
    Index edge_;

    /**
     * @brief Neighbor.
     */
    Index neighbor_ = kMissing;

    /**
     * @brief First.
     */
    Index first_ = kMissing;
};

/**
 * @brief Computes a unit normal from both diagonals.
 * @param points Current grid coordinates.
 * @param q Four cyclic indices.
 * @return Consistently oriented patch normal.
 */
Vec Normal(const std::vector<Vec>& points, const Quad& q) {
    return glm::normalize(glm::cross(points[q[2]] - points[q[0]], points[q[3]] - points[q[1]]));
}

/**
 * @brief Links opposite edges and adjacent patches before rounding the mean grid interval count.
 * @param patches Oriented patch domains.
 * @param field Domain vertices and per-triangle spacing.
 * @param sides Shared edge records populated during the traversal.
 * @return Integer lengths per directed edge, or an empty vector for an invalid seam.
 */
std::vector<Index> Lengths(
    std::span<const Quad>               patches,
    const Field&                        field,
    std::unordered_map<uint64_t, Side>& sides) {
    std::vector<Index> root(2 * patches.size());
    std::iota(root.begin(), root.end(), 0u);
    auto find = [&](Index i) {
        while (root[i] != i) {
            root[i] = root[root[i]];
            i       = root[i];
        }

        return i;
    };
    std::vector<double> lengths(root.size());
    std::vector<double> scales(field.points_.size());
    std::vector<int>    samples(scales.size());
    for (Index i = 0; i < field.corners_.size(); ++i) {
        scales[field.corners_[i]] += field.spacing_[i / 3];
        ++samples[field.corners_[i]];
    }
    const double average =
        std::accumulate(field.spacing_.begin(), field.spacing_.end(), 0.) / field.spacing_.size();
    for (Index i = 0; i < scales.size(); ++i) {
        scales[i] = samples[i] ? scales[i] / samples[i] : average;
    }

    for (Index f = 0; f < patches.size(); ++f) {
        const auto& q = patches[f];
        for (Index j = 0; j < 4; ++j) {
            const auto a = q[j], b = q[(j + 1) % 4], group = 2 * f + j % 2;
            const auto [it, first] = sides.try_emplace(Key(a, b), Side{4 * f + j});
            if (!first) {
                auto&      side = it->second;
                const auto e    = side.edge_;
                if (side.neighbor_ != kMissing || patches[e / 4][e % 4] != b) {
                    return {};
                }
                side.neighbor_ = f;
                const auto u = find(group), v = find(2 * (e / 4) + e % 2);
                root[std::max(u, v)] = std::min(u, v);
            }
            lengths[group] +=
                glm::length(field.points_[a] - field.points_[b]) / (scales[a] + scales[b]);
        }
    }

    /*
     * Every track has a single integer variable. Averaging the continuous side
     * lengths before rounding minimizes squared disagreement within the track.
     */
    std::vector<Index> counts(root.size(), 1);
    for (Index i = 0; i < root.size(); ++i) {
        const auto parent = find(i);
        if (parent != i) {
            lengths[parent] += lengths[i];
            ++counts[parent];
        }
    }

    for (Index i = 0; i < root.size(); ++i) {
        if (root[i] == i) {
            const auto length = std::round(lengths[i] / counts[i]);
            if (length >= kMissing || !std::isfinite(length)) {
                return {};
            }
            counts[i] = static_cast<Index>(std::max(1., length));
        } else {
            counts[i] = counts[root[i]];
        }
    }

    return counts;
}

/**
 * @brief Checks each corner against its patch orientation at output precision.
 * @param points Proposed grid positions.
 * @param q Candidate cell.
 * @param normal Reference normal before projection.
 * @return True if all four corners have positive signed area.
 */
bool Valid(const std::vector<Vec>& points, const Quad& q, Vec normal) {
    for (int j = 0; j < 4; ++j) {
        const Vec a = glm::vec3(points[q[j]]);
        const Vec b = glm::vec3(points[q[(j + 1) % 4]]);
        const Vec c = glm::vec3(points[q[(j + 2) % 4]]);
        if (!(glm::dot(glm::cross(b - a, c - b), normal) > 0)) {
            return false;
        }
    }

    return true;
}

/**
 * @brief Relaxes free grid nodes and backtracks projections that would fold a cell.
 * @param source Original surface for nearest point queries.
 * @param points Grid vertices updated in place.
 * @param cells Grid connectivity.
 * @param fixed Feature and boundary constraints.
 * @return Whether all final cells remain valid at float precision.
 */
bool Relax(
    const TriangleProjector&       source,
    std::vector<Vec>&              points,
    std::span<const Quad>          cells,
    std::span<const unsigned char> fixed) {
    std::vector<Vec> normals;
    normals.reserve(cells.size());
    std::vector<int> degree(points.size());
    for (const auto& q : cells) {
        normals.push_back(Normal(points, q));
        if (!Valid(points, q, normals.back())) {
            return false;
        }

        for (auto id : q) {
            degree[id] += 2;
        }
    }
    std::vector<Vec> proposal(points.size());
    for (int pass = 0; pass < 6; ++pass) {
        std::fill(proposal.begin(), proposal.end(), Vec(0));
        for (const auto& q : cells) {
            for (int j = 0; j < 4; ++j) {
                proposal[q[j]] += points[q[(j + 1) % 4]] + points[q[(j + 3) % 4]];
            }
        }

        for (size_t i = 0; i < points.size(); ++i) {
            if (fixed[i] || !pass) {
                proposal[i] = source.Project(points[i]);
            } else {
                proposal[i] = source.Project(0.5 * (points[i] + proposal[i] / double(degree[i])));
            }
        }

        for (int retry = 0;; ++retry) {
            bool valid = true;
            for (size_t i = 0; i < cells.size(); ++i) {
                const auto& q = cells[i];
                if (!Valid(proposal, q, normals[i])) {
                    valid = false;
                    for (auto id : q) {
                        proposal[id] = retry < 5 ? 0.5 * (proposal[id] + points[id]) : points[id];
                    }
                }
            }
            if (valid) {
                break;
            }
        }
        points.swap(proposal);
    }

    return true;
}
}

/**
 * @brief Emits bilinear patches with shared side samples and optional surface relaxation.
 * @param source Original mesh acceleration structure.
 * @param field Solved positions and spacing.
 * @param patches Four-sided domains.
 * @param sharp Whether to constrain crease samples.
 * @param boundary Whether to lock open sides.
 * @param regular Whether the source is covered by flat rectangular patches.
 * @return Resulting quad soup or null if the grid cannot be represented.
 */
std::shared_ptr<Soup> Resample(
    const TriangleProjector& source,
    const Field&             field,
    std::span<const Quad>    patches,
    bool                     sharp,
    bool                     boundary,
    bool                     regular) {
    std::unordered_map<uint64_t, Side> sides;
    sides.reserve(patches.size() * 2);
    const auto lengths = Lengths(patches, field, sides);
    if (lengths.empty()) {
        return {};
    }
    uint64_t count = 0;
    for (size_t i = 0; i < patches.size(); ++i) {
        count += uint64_t(lengths[i * 2]) * lengths[i * 2 + 1];
        if (count > kMissing / 4) {
            return {};
        }
    }
    std::vector<Vec>           points;
    std::vector<Quad>          cells;
    std::vector<unsigned char> fixed;
    std::vector<Index>         remap(field.points_.size(), kMissing);
    points.reserve(count);
    cells.reserve(count);
    fixed.reserve(count);
    auto add = [&](Vec position, bool lock) {
        const Index id = points.size();
        points.push_back(position);
        fixed.push_back(lock);
        return id;
    };
    std::vector<Index> grid;
    for (Index f = 0; f < patches.size(); ++f) {
        const auto& q     = patches[f];
        const auto  width = lengths[f * 2], height = lengths[f * 2 + 1], stride = width + 1;
        grid.resize(stride * (height + 1));
        const auto normal = Normal(field.points_, q);
        for (int j = 0; j < 4; ++j) {
            const auto a = q[j], b = q[(j + 1) % 4];
            auto&      side    = sides.at(Key(a, b));
            const auto g       = side.neighbor_;
            const bool lock    = g == kMissing
                                     ? boundary
                                     : (sharp && glm::dot(
                                                  Normal(field.points_, patches[side.edge_ / 4]),
                                                  Normal(field.points_, patches[g])) < 0.5);
            const auto n       = j % 2 ? height : width;
            const bool reverse = side.edge_ / 4 != f;
            if (!reverse) {
                side.first_ = points.size();
                for (Index i = 1; i < n; ++i) {
                    add(glm::mix(field.points_[a], field.points_[b], double(i) / n), lock);
                }
            }

            for (Index i = 0; i <= n; ++i) {
                Index id;
                if (i == 0 || i == n) {
                    const auto vertex = i == 0 ? a : b;
                    auto&      index  = remap[vertex];
                    if (index == kMissing) {
                        index = add(field.points_[vertex], lock);
                    }
                    fixed[index] |= lock;
                    id = index;
                } else {
                    id = side.first_ + (reverse ? n - i : i) - 1;
                }
                const auto offset = j == 0   ? i
                                    : j == 1 ? i * stride + width
                                    : j == 2 ? height * stride + width - i
                                             : (height - i) * stride;
                grid[offset]      = id;
            }
        }

        for (Index y = 1; y < height; ++y) {
            const Vec left = points[grid[y * stride]], right = points[grid[y * stride + width]];
            for (Index x = 1; x < width; ++x) {
                grid[y * stride + x] = add(glm::mix(left, right, double(x) / width), false);
            }
        }

        for (Index y = 0; y < height; ++y) {
            for (Index x = 0; x < width; ++x) {
                const auto i = y * stride + x;
                const Quad cell{grid[i], grid[i + 1], grid[i + 1 + stride], grid[i + stride]};
                if (!Valid(points, cell, normal)) {
                    return {};
                }
                cells.push_back(cell);
            }
        }
    }
    if (!regular && !Relax(source, points, cells, fixed)) {
        return {};
    }
    SoupCreator creator;
    creator.ReserveVerticesCount(points.size());
    creator.ReserveFacesCount(cells.size());
    for (const auto& point : points) {
        creator.AddVertex(glm::vec3(point));
    }

    for (const auto& q : cells) {
        creator.AddQuad(q[0], q[1], q[2], q[3]);
    }

    return creator.Build();
}
}
