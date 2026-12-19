/**
 * @file quad-holes.cc
 * @brief Traces short open rings and filters branching boundaries in a diagnostic grid.
 */

#include "quad-patch.h"

#include <algorithm>
#include <map>
#include <set>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {
namespace {
using Ring = GridPatch::Ring;

/**
 * @brief Checks whether a point projects inside a triangle using barycentric coordinates.
 * @param p Point to project.
 * @param a Triangle origin.
 * @param b Second corner.
 * @param c Third corner.
 * @return True for an occupied or degenerate ear.
 */
bool Occupied(Vec p, Vec a, Vec b, Vec c) {
    const auto   u = b - a, v = c - a, q = p - a;
    const double x = glm::dot(u, u), y = glm::dot(u, v), z = glm::dot(v, v);
    const double i = glm::dot(q, u), j = glm::dot(q, v);
    const double d = x * z - y * y, s = i * z - j * y, t = j * x - i * y;
    return d <= 0 || (s >= 0 && t >= 0 && s + t <= d);
}

/**
 * @brief Records directed edges of the current cell collection.
 * @param faces Input rings.
 * @return The last owner of each oriented side.
 */
GridPatch::EdgeMap Owners(const GridPatch::Faces& faces) {
    GridPatch::EdgeMap owner;
    owner.reserve(faces.size() * 4);
    for (Index f = 0; f < faces.size(); ++f) {
        const auto& row = faces[f];
        for (size_t i = 0; i < row.size(); ++i) {
            owner[GridPatch::Side(row[i], row[(i + 1) % row.size()])] = f;
        }
    }
    return owner;
}
}

/**
 * @brief Traces directed boundary chains and clips ears with near-parallel exterior sides.
 */
void GridPatch::Fill() {
    auto                  owner = Owners(faces_);
    std::vector<uint64_t> open;
    for (const auto& [key, face] : owner) {
        if (!owner.contains(Side(Index(key), Index(key >> 32)))) {
            open.push_back(key);
        }
    }
    std::sort(open.begin(), open.end());
    std::unordered_map<Index, Set> next;
    for (auto key : open) {
        next[Index(key >> 32)].insert(Index(key));
    }
    const auto append = [&](Ring cell) {
        for (size_t i = 0; i < cell.size(); ++i) {
            owner[Side(cell[i], cell[(i + 1) % cell.size()])] = Index(faces_.size());
        }
        faces_.push_back(std::move(cell));
    };
    while (!next.empty()) {
        auto it = next.begin();
        Ring loop;
        bool closed = false;
        Set  visited;
        while (it != next.end()) {
            const auto a = it->first;
            if (!visited.insert(a).second) {
                closed = loop.size() >= 3 && a == loop.front();
                break;
            }
            loop.push_back(a);
            if (it->second.size() != 1) {
                break;
            }
            it = next.find(*it->second.begin());
        }
        for (auto v : loop) {
            next.erase(v);
        }
        if (!closed || loop.size() > 65) {
            continue;
        }
        /*
         * The reference repeats the terminal four-sided cap when a scored
         * pass leaves four vertices. Preserve this for isolated comparison.
         * These provisional faces must pass solid validation before use.
         */
        for (bool scored : {true, false}) {
            if (!scored && loop.size() < 4) {
                break;
            }
            while (loop.size() > 4) {
                const auto                             n = loop.size();
                std::vector<std::pair<size_t, double>> rank;
                rank.reserve(n);
                const auto pos = [&](size_t i) { return points_[loop[i % n]]; };
                for (size_t i = 0; i < n; ++i) {
                    auto   a = pos(i + n - 1) - pos(i), b = pos(i + 2) - pos(i + 1);
                    double length = glm::length(a) * glm::length(b);
                    rank.emplace_back(i, length > 0 ? glm::dot(a, b) / length : 0);
                }
                std::sort(rank.begin(), rank.end(), [](const auto& a, const auto& b) {
                    return a.second < b.second;
                });
                bool changed = false;
                for (auto r = rank.rbegin(); r != rank.rend(); ++r) {
                    if (scored && r->second <= 0) {
                        break;
                    }
                    const auto i = r->first, j = (i + 1) % n;
                    Ring       ear{loop[(i + 2) % n], loop[j], loop[i], loop[(i + n - 1) % n]};
                    bool       conflict = false;
                    for (size_t k = 0; k < 4; ++k) {
                        conflict |= owner.contains(Side(ear[k], ear[(k + 1) % 4]));
                    }
                    if (conflict) {
                        continue;
                    }
                    const auto a = points_[ear[0]], b = points_[ear[1]], c = points_[ear[2]],
                               d = points_[ear[3]];
                    for (size_t k = 3; k < n - 1; ++k) {
                        auto p = pos(i + k);
                        if (Occupied(p, a, b, c) || Occupied(p, c, d, a)) {
                            conflict = true;
                            break;
                        }
                    }
                    if (conflict) {
                        continue;
                    }
                    append(std::move(ear));
                    loop.erase(loop.begin() + std::max(i, j));
                    loop.erase(loop.begin() + std::min(i, j));
                    changed = true;
                    break;
                }
                if (!changed) {
                    break;
                }
            }
            if (loop.size() <= 4) {
                append(Ring(loop.rbegin(), loop.rend()));
            }
        }
    }
}

/**
 * @brief Keeps the largest oriented component after removing faces touching branching rims.
 */
void GridPatch::Clean() {
    while (!faces_.empty()) {
        auto              owner = Owners(faces_);
        Ring              largest;
        std::vector<bool> visited(faces_.size());
        for (Index seed = 0; seed < faces_.size(); ++seed) {
            if (visited[seed]) {
                continue;
            }
            Ring queue{seed};
            visited[seed] = true;
            for (size_t i = 0; i < queue.size(); ++i) {
                const auto& row = faces_[queue[i]];
                for (size_t j = 0; j < row.size(); ++j) {
                    auto it = owner.find(Side(row[(j + 1) % row.size()], row[j]));
                    if (it != owner.end() && !visited[it->second]) {
                        visited[it->second] = true;
                        queue.push_back(it->second);
                    }
                }
            }
            if (queue.size() > largest.size()) {
                largest = std::move(queue);
            }
        }
        Faces retained;
        retained.reserve(largest.size());
        for (auto id : largest) {
            retained.push_back(std::move(faces_[id]));
        }
        faces_.swap(retained);
        owner = Owners(faces_);
        std::vector<Index> rim(points_.size());
        for (const auto& [key, f] : owner) {
            const auto a = Index(key >> 32), b = Index(key);
            if (!owner.contains(Side(b, a))) {
                ++rim[a];
                ++rim[b];
            }
        }
        if (!std::erase_if(faces_, [&](const Ring& row) {
                return std::any_of(row.begin(), row.end(), [&](Index v) { return rim[v] > 2; });
            })) {
            break;
        }
    }
    Fill();
    Compact();
}

/**
 * @brief Renumbers only used vertices and updates the pending smoothing centers.
 */
void GridPatch::Compact() {
    std::vector<Index> remap(points_.size(), UINT32_MAX);
    for (const auto& row : faces_) {
        for (auto v : row) {
            remap[v] = 0;
        }
    }
    Index count = 0;
    for (Index i = 0; i < remap.size(); ++i) {
        if (remap[i] != UINT32_MAX) {
            points_[count] = points_[i];
            remap[i]       = count++;
        }
    }
    points_.resize(count);
    for (auto& row : faces_) {
        for (auto& v : row) {
            v = remap[v];
        }
    }
}

/**
 * @brief Renumbers the revised grid by first use before a local three-ring relaxation.
 * @param seeds Original vertex numbers in the affected region.
 */
void GridPatch::Finish(const Set& seeds) {
    if (seeds.empty()) {
        return;
    }
    std::erase_if(faces_, [](const Ring& row) { return row.empty(); });
    std::vector<Index> remap(points_.size(), UINT32_MAX);
    std::vector<Vec>   compact;
    compact.reserve(points_.size());
    Set next;
    for (auto& row : faces_) {
        for (auto& v : row) {
            if (remap[v] == UINT32_MAX) {
                remap[v] = Index(compact.size());
                compact.push_back(points_[v]);
                if (seeds.contains(v)) {
                    next.insert(remap[v]);
                }
            }
            v = remap[v];
        }
    }
    points_.swap(compact);
    Smooth(&next);
}
}
