/**
 * @file quad-hexagon.cc
 * @brief Repartitions four quads around a pair of adjacent valence-three points.
 */

#include "quad-stars.h"

#include <cmath>
#include <iterator>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {

/**
 * @brief Replaces two interior three-valent vertices by a flow-aligned hexagon diagonal.
 */
void GridPatch::EdgePairs() {
    GridStars g(*this);
    Set       seeds;
    for (;;) {
        g.Build();
        Set        busy, remove;
        Faces      added;
        const auto degree = [&](Index v) { return int(g.neighbors_[v].size()); };
        for (auto key : g.Interior()) {
            const Index a = Index(key >> 32), b = Index(key);
            if (degree(a) != 3 || degree(b) != 3 || g.fans_[a].size() != 3 ||
                g.fans_[b].size() != 3) {
                continue;
            }
            Ring cells;
            std::set_union(
                g.fans_[a].begin(),
                g.fans_[a].end(),
                g.fans_[b].begin(),
                g.fans_[b].end(),
                std::back_inserter(cells));
            const auto available = [&](Index f) {
                const auto& row = faces_[f];
                return GridStars::Simple(row, 4) &&
                       std::none_of(row.begin(), row.end(), [&](Index v) {
                           return g.border_[v] || busy.contains(v);
                       });
            };
            if (cells.size() != 4 || !std::all_of(cells.begin(), cells.end(), available)) {
                continue;
            }
            GridStars::Edges buried;
            const auto       rim = g.Boundary(cells, UINT32_MAX, buried);
            if (rim.size() != 6 || buried.size() != 5) {
                continue;
            }
            Vec normal(0);
            for (auto f : cells) {
                normal += g.Normal(faces_[f]);
            }
            std::unordered_map<Index, int> loss;
            for (auto edge : buried) {
                ++loss[Index(edge >> 32)];
                ++loss[Index(edge)];
            }
            const auto flow = [&](size_t i) {
                Index      v    = rim[i];
                const auto dir  = points_[rim[(i + 3) % 6]] - points_[v];
                double     best = -2;
                for (auto u : g.neighbors_[v]) {
                    if (u == a || u == b || u == rim[(i + 1) % 6] || u == rim[(i + 5) % 6]) {
                        continue;
                    }
                    auto   d      = points_[v] - points_[u];
                    double length = glm::length(d) * glm::length(dir);
                    best          = std::max(best, length > 0 ? glm::dot(d, dir) / length : 0.);
                }
                return best < -1 ? 0. : best;
            };
            int penalty = 2;
            for (auto v : rim) {
                penalty += std::abs(degree(v) - 4);
            }
            double alignment = 0;
            Faces  best;
            for (size_t i = 0; i < 3; ++i) {
                if (g.Linked(rim[i], rim[i + 3])) {
                    continue;
                }
                int score = 0;
                for (size_t j = 0; j < 6; ++j) {
                    const int n = degree(rim[j]) - loss[rim[j]] + (j % 3 == i);
                    if (n < 3) {
                        score = penalty + 1;
                        break;
                    }
                    score += std::abs(n - 4);
                }
                if (score > penalty) {
                    continue;
                }
                Faces  trial;
                double quality = flow(i) + flow(i + 3);
                for (auto k : {i, i + 3}) {
                    Ring row{rim[k], rim[(k + 1) % 6], rim[(k + 2) % 6], rim[(k + 3) % 6]};
                    if (glm::dot(normal, g.Normal(row)) <= 0) {
                        break;
                    }
                    quality += g.Quality(row);
                    trial.push_back(std::move(row));
                }
                if (trial.size() == 2 && (best.empty() || score < penalty || quality > alignment)) {
                    penalty   = score;
                    alignment = quality;
                    best      = std::move(trial);
                }
            }
            if (best.empty()) {
                continue;
            }
            remove.insert(cells.begin(), cells.end());
            for (auto f : cells) {
                busy.insert(faces_[f].begin(), faces_[f].end());
            }
            for (auto& row : best) {
                added.push_back(std::move(row));
            }
            seeds.insert(rim.begin(), rim.end());
        }
        if (added.empty()) {
            break;
        }
        for (auto f : remove) {
            faces_[f].clear();
        }
        std::erase_if(faces_, [](const auto& row) { return row.empty(); });
        for (auto& row : added) {
            faces_.push_back(std::move(row));
        }
    }
    Finish(seeds);
}
}
