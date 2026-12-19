/**
 * @file quad-patch.cc
 * @brief Fits provisional polygons to the sampled surface and partitions large cells.
 */

#include "quad-patch.h"

#include "base/math/nearest.h"
#include "base/parallel/parallel.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {

/**
 * @brief Builds a single hierarchy shared by all subsequent smoothing passes.
 * @param target Resampled source triangles in model space.
 */
GridPatch::GridPatch(const Field& target) : target_(target), boxes_(target.normals_.size()) {
    for (size_t i = 0; i < target.corners_.size(); ++i) {
        boxes_[i / 3].Extend(target.points_[target.corners_[i]]);
    }
    tree_.Build(boxes_);
}

/**
 * @brief Anchors the boundary and projects a relaxed one-ring mean at each iteration.
 * @param seeds Optional centers for a local three-ring update.
 */
void GridPatch::Smooth(const Set* seeds) {
    if ((seeds && seeds->empty()) || faces_.empty()) {
        return;
    }
    std::vector<Set>      links(points_.size());
    std::vector<uint64_t> sides;
    sides.reserve(4 * faces_.size());
    std::vector<unsigned char> free(points_.size(), 1);
    if (seeds) {
        std::vector<unsigned char> touched(points_.size()), inside(faces_.size());
        for (auto v : *seeds) {
            touched[v] = 1;
        }
        for (int ring = 0; ring < 3; ++ring) {
            for (size_t f = 0; f < faces_.size(); ++f) {
                for (auto v : faces_[f]) {
                    inside[f] |= touched[v];
                }
            }
            for (size_t f = 0; f < faces_.size(); ++f) {
                if (inside[f]) {
                    for (auto v : faces_[f]) {
                        touched[v] = 1;
                    }
                }
            }
        }
        for (size_t f = 0; f < faces_.size(); ++f) {
            if (!inside[f]) {
                for (auto v : faces_[f]) {
                    free[v] = 0;
                }
            }
        }
    }
    for (const auto& row : faces_) {
        for (size_t i = 0; i < row.size(); ++i) {
            auto a = row[i], b = row[(i + 1) % row.size()];
            if (free[a]) {
                links[a].insert(b);
            }
            if (free[b]) {
                links[b].insert(a);
            }
            sides.push_back(Key(a, b));
        }
    }

    /*
     * Keep the original lexicographic summation order, without allocating
     * a tree node for every side at each local relaxation.
     */
    std::sort(sides.begin(), sides.end());
    double length = 0;
    size_t count  = 0;
    for (size_t start = 0; start < sides.size();) {
        const auto edge = sides[start];
        const auto a = Index(edge >> 32), b = Index(edge);
        size_t     next = start + 1;
        while (next < sides.size() && sides[next] == edge) {
            ++next;
        }
        if (next == start + 1) {
            free[a] = free[b] = 0;
        }
        length += glm::length(points_[a] - points_[b]);
        ++count;
        start = next;
    }
    if (!(length > 0)) {
        return;
    }
    length /= count;
    Ring active;
    for (Index v = 0; v < points_.size(); ++v) {
        if (free[v] && !links[v].empty()) {
            active.push_back(v);
        }
    }
    std::vector<Vec> next(points_);
    for (int step = 0; step < 5; ++step) {
        Base::ParallelFor(active.size(), 128, [&](size_t index) {
            const auto v = active[index];
            Vec        sum(0);
            for (auto u : links[v]) {
                sum += points_[u];
            }
            auto   p    = points_[v] + .5 * (sum / double(links[v].size()) - points_[v]);
            Vec    hit  = p;
            double best = std::numeric_limits<double>::infinity();
            for (int scale : {1, 2, 4, 8}) {
                Bounds query;
                query.Extend(p - length * scale);
                query.Extend(p + length * scale);
                tree_.Overlap(query, 0, [&](Index f) {
                    if (!query.Overlaps(boxes_[f])) {
                        return;
                    }
                    const auto vertex = [&](Index i) {
                        return target_.points_[target_.corners_[3 * f + i]];
                    };
                    auto   q    = Math::Nearest::OnTriangle(p, vertex(0), vertex(1), vertex(2));
                    double dist = glm::dot(q - p, q - p);
                    if (dist < best) {
                        hit  = q;
                        best = dist;
                    }
                });
                if (std::isfinite(best)) {
                    break;
                }
            }
            next[v] = hit;
        });
        points_.swap(next);
    }
}

/**
 * @brief Scores opposite diagonals by continuation alignment and right-angle quality.
 * @param degree Number of sides in the cells to split.
 */
void GridPatch::Split(size_t degree) {
    if (degree != 6 && degree != 7) {
        return;
    }
    std::vector<Set> links(points_.size());
    for (const auto& row : faces_) {
        for (size_t i = 0; i < row.size(); ++i) {
            auto a = row[i], b = row[(i + 1) % row.size()];
            links[a].insert(b);
            links[b].insert(a);
        }
    }
    const auto axis = [&](Index a, Index b) {
        Vec        d      = points_[b] - points_[a];
        const auto length = glm::length(d);
        return length > 0 ? d / length : Vec(0);
    };
    Faces output;
    output.reserve(faces_.size());
    for (auto& row : faces_) {
        const size_t n = row.size();
        if (n != degree || Set(row.begin(), row.end()).size() != n) {
            output.push_back(std::move(row));
            continue;
        }
        const auto at   = [&](size_t i) { return row[i % n]; };
        const auto flow = [&](size_t i, Index other) {
            const auto a     = at(i);
            double     score = -2;
            for (auto u : links[a]) {
                if (u != at(i + n - 1) && u != at(i + 1) && u != other) {
                    score = std::max(score, glm::dot(axis(u, a), axis(a, other)));
                }
            }
            return score < -1 ? 0. : score;
        };
        const auto cost = [&](size_t i, size_t count) {
            double total = 0;
            for (size_t k = 0; k < count; ++k) {
                const auto a = at(i + k);
                total += std::abs(glm::dot(
                    axis(a, at(i + (k + count - 1) % count)), axis(a, at(i + (k + 1) % count))));
            }
            return total / count;
        };
        size_t cut  = n;
        double best = -std::numeric_limits<double>::infinity();
        for (size_t i = 0; i < (n == 6 ? 3 : n); ++i) {
            if (links[at(i)].contains(at(i + 3))) {
                continue;
            }
            const double score =
                flow(i, at(i + 3)) + flow(i + 3, at(i)) - cost(i, 4) - cost(i + 3, n - 2);
            if (score > best) {
                cut  = i;
                best = score;
            }
        }
        if (cut != n) {
            std::rotate(row.begin(), row.begin() + cut, row.end());
            links[row[0]].insert(row[3]);
            links[row[3]].insert(row[0]);
            output.emplace_back(row.begin(), row.begin() + 4);
            row.push_back(row.front());
            row.erase(row.begin(), row.begin() + 3);
        }
        output.push_back(std::move(row));
    }
    faces_.swap(output);
}
}
