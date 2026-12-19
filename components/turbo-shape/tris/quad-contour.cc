/**
 * @file quad-contour.cc
 * @brief Reconstructs periodic strips when neighboring planar contours have unequal sizes.
 */

#include "quad-resample.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {
namespace {
using Row  = std::vector<Index>;
using Rows = std::vector<Row>;

/**
 * @brief Finds a planar seed ring through a vertex without assuming the order of input IDs.
 * @param field Oriented triangle connectivity.
 * @param head Outgoing halfedge per vertex.
 * @param seed Vertex to include in the contour.
 * @return Directed edge cycle or an empty list if the plane branches or remains open.
 */
Row FindSection(const Field& field, const Row& head, Index seed) {
    const auto& p    = field.points_;
    const auto& id   = field.corners_;
    const auto  turn = [&](Index e) { return Next(field.twin_[e]); };
    const auto  tip  = [&](Index e) { return id[Next(e)]; };
    Row         fan;
    Index       start = head[seed];
    do {
        fan.push_back(start);
        if (fan.size() > 16) {
            return {};
        }
        start = turn(start);
    } while (start != head[seed]);

    /*
     * Two successive contour segments determine the cutting plane.
     * Stop at a branch, repeated node or highly irregular vertex fan.
     */
    Row loop, best;
    for (auto left : fan) {
        for (auto right : fan) {
            if (left >= right) {
                continue;
            }
            const Vec  a = p[tip(left)] - p[seed], b = p[tip(right)] - p[seed];
            const auto n = glm::cross(a, b);
            if (!(glm::dot(a, b) < 0 && glm::length(n) > 1.e-4 * glm::length(a) * glm::length(b))) {
                continue;
            }
            const auto tolerance =
                1.e-4 * glm::length(n) * std::max(glm::length(a), glm::length(b));
            loop.assign(1, left);
            for (size_t i = 0; i < 512; ++i) {
                const Index current = tip(loop.back());
                if (current == seed) {
                    if (loop.size() >= 6 && field.twin_[loop.back()] == right &&
                        (best.empty() || loop.size() < best.size())) {
                        best = loop;
                    }
                    break;
                }
                auto     e = head[current], choice = UINT32_MAX;
                unsigned count = 0;
                do {
                    if (tip(e) != id[loop.back()] &&
                        std::abs(glm::dot(p[tip(e)] - p[seed], n)) <= tolerance) {
                        if (choice != UINT32_MAX) {
                            choice = UINT32_MAX;
                            break;
                        }
                        choice = e;
                    }
                    e = turn(e);
                    if (++count > 16) {
                        return {};
                    }
                } while (e != head[current]);
                if (choice == UINT32_MAX) {
                    break;
                }
                loop.push_back(choice);
            }
        }
    }
    return best;
}

/**
 * @brief Walks the triangles between successive contours and verifies a complete period.
 * @param field Prepared closed source.
 * @param head First outgoing edge per vertex.
 * @param seed Unvisited start of a component.
 * @param seen Marks vertices assigned to a row or an earlier component.
 * @return Ordered rows for this shell, empty on a branch or a partial closing seam.
 */
Rows FollowSections(const Field& field, const Row& head, Index seed, Row& seen) {
    const auto& id = field.corners_;
    /*
     * Walk from each edge to the fan at its tip. Passing an intervening
     * triangle contributes one outgoing edge to the far boundary, so a
     * strip can add or lose vertices without splitting the new grid.
     */
    Rows       rows;
    auto       row = FindSection(field, head, seed);
    const auto tip = [&](Index e) { return id[Next(e)]; };
    while (!row.empty()) {
        const auto label = Index(rows.size() + 1);
        for (auto e : row) {
            if (seen[id[e]]) {
                return {};
            }
            seen[id[e]] = label;
        }
        Row next;
        for (size_t i = 0; i < row.size(); ++i) {
            auto       e    = Next(row[i]);
            const auto stop = row[(i + 1) % row.size()];
            for (unsigned step = 0;; ++step) {
                if (step >= 16) {
                    return {};
                }
                e = Next(field.twin_[e]);
                if (e == stop) {
                    break;
                }
                if (seen[tip(e)] == label) {
                    return {};
                }
                next.push_back(field.twin_[Next(e)]);
            }
        }
        rows.push_back(std::move(row));
        if (next.size() < 6 || next.size() > 512) {
            return {};
        }
        for (size_t i = 0; i < next.size(); ++i) {
            if (tip(next[i]) != id[next[(i + 1) % next.size()]]) {
                return {};
            }
        }
        if (seen[id[next.front()]]) {
            const auto& first = rows.front();
            if (rows.size() < 6 || next.size() != first.size()) {
                return {};
            }
            const auto pivot = std::find(next.begin(), next.end(), first.front());
            if (pivot == next.end()) {
                return {};
            }
            std::rotate(next.begin(), pivot, next.end());
            if (next != first) {
                return {};
            }
            return rows;
        }
        row = std::move(next);
    }
    return {};
}

/**
 * @brief Transports an axis by the shortest rotation between adjacent section normals.
 * @param axis Unit vector orthogonal to the previous normal.
 * @param from Previous unit normal.
 * @param to Next unit normal in the same hemisphere.
 * @return Unit vector in the next section plane.
 */
Vec Transport(Vec axis, Vec from, Vec to) {
    return glm::normalize(axis - (from + to) * (glm::dot(axis, to) / (1. + glm::dot(from, to))));
}

/**
 * @brief Resamples star-shaped rows while distributing closing twist over a whole period.
 * @param field Triangle positions and directed corner IDs.
 * @param rows Simple oriented edge cycles on one component.
 * @param lattice Uniform samples passed to periodic resampling.
 * @param cells Complete wrapped cells accumulated across components.
 * @return True if all angles advance monotonically in a continuous family of planes.
 */
bool AlignSections(const Field& field, const Rows& rows, Field& lattice, std::vector<Quad>& cells) {
    const auto       point  = [&](Index edge) { return field.points_[field.corners_[edge]]; };
    const auto       height = Index(rows.size());
    std::vector<Vec> origins(height), normals(height), axes(height);
    size_t           count = 0;
    for (Index j = 0; j < height; ++j) {
        const auto& row = rows[j];
        count += row.size();
        Vec center(0), normal(0);
        for (auto e : row) {
            center += point(e);
        }
        center /= double(row.size());
        for (auto e : row) {
            normal += glm::cross(point(e) - center, point(Next(e)) - center);
        }
        if (!(glm::dot(normal, normal) > 0)) {
            return false;
        }
        origins[j] = center;
        normals[j] = glm::normalize(normal);
        if (j && glm::dot(normals[j - 1], normals[j]) <= 0) {
            return false;
        }
        axes[j] = j ? Transport(axes[j - 1], normals[j - 1], normals[j])
                    : glm::normalize(point(row.front()) - center);
    }
    if (glm::dot(normals.back(), normals[0]) <= 0) {
        return false;
    }
    /*
     * Parallel transport need not return to the initial axis. Spread the
     * remaining rotation over all sections to avoid an isolated helical seam.
     */
    const auto end = Transport(axes.back(), normals.back(), normals[0]);
    const auto twist =
        std::atan2(glm::dot(normals[0], glm::cross(end, axes[0])), glm::dot(end, axes[0]));
    constexpr double kTurn = 2. * std::numbers::pi;
    /*
     * Interpolate in angles within each planar cross section. Refuse
     * reversed angular order before producing any cells for that row.
     */
    const auto          width  = Index(count / height);
    const auto          offset = Index(lattice.points_.size());
    std::vector<double> angles;
    for (Index j = 0; j < height; ++j) {
        const auto& row = rows[j];
        const auto  y   = glm::cross(normals[j], axes[j]);
        angles.clear();
        double previous = 0;
        for (auto e : row) {
            const auto d = point(e) - origins[j];
            if (std::abs(glm::dot(d, normals[j])) > 1.e-3 * glm::length(d)) {
                return false;
            }
            const auto angle = std::atan2(glm::dot(d, y), glm::dot(d, axes[j]));
            if (angles.empty()) {
                angles.push_back(angle);
            } else {
                const auto delta = std::remainder(angle - previous, kTurn);
                if (!(delta > 0)) {
                    return false;
                }
                angles.push_back(angles.back() + delta);
            }
            previous = angle;
        }
        if (!(angles.back() < angles.front() + kTurn)) {
            return false;
        }
        angles.push_back(angles.front() + kTurn);
        for (Index i = 0; i < width; ++i) {
            auto x = kTurn * i / width + twist * j / height;
            x -= kTurn * std::floor((x - angles.front()) / kTurn);
            const auto it = std::upper_bound(angles.begin() + 1, angles.end() - 1, x);
            const auto k  = size_t(it - angles.begin() - 1);
            const auto t  = (x - angles[k]) / (angles[k + 1] - angles[k]);
            lattice.points_.push_back(glm::mix(point(row[k]), point(Next(row[k])), t));
            const auto a = offset + j * width, b = offset + ((j + 1) % height) * width,
                       next = (i + 1) % width;
            cells.push_back({a + i, a + next, b + next, b + i});
        }
    }
    return true;
}
}

/**
 * @brief Builds regular annular charts on closed tubes with changing contour sizes.
 * @param field Prepared triangle surface without guides.
 * @param source Projection tree of the original triangles.
 * @param limit Maximum number of output cells.
 * @param domain Shared vertices of the reduced periodic mesh.
 * @return Uniform quad cells or none when any shell lacks a complete cycle.
 */
std::vector<Quad>
ContourGrid(const Field& field, const TriangleProjector& source, size_t limit, Field& domain) {
    if (!field.constraints_.empty() || field.normals_.size() != 2 * field.points_.size()) {
        return {};
    }
    Row head(field.points_.size(), UINT32_MAX), seen(head.size());
    for (Index i = 0; i < field.corners_.size(); ++i) {
        head[field.corners_[i]] = i;
    }
    Field             lattice;
    std::vector<Quad> cells;
    for (Index seed = 0; seed < head.size(); ++seed) {
        if (seen[seed]) {
            continue;
        }
        if (head[seed] == UINT32_MAX) {
            return {};
        }
        const auto rows = FollowSections(field, head, seed, seen);
        if (rows.empty() || !AlignSections(field, rows, lattice, cells)) {
            return {};
        }
    }
    return PeriodicGrid(lattice, cells, source, limit, true, domain);
}
}
