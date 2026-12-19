/**
 * @file quad-fans.cc
 * @brief Converts three kinds of mixed triangle fans to oriented four-quad patches.
 */

#include "quad-stars.h"

#include <cmath>
#include <limits>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {
namespace {
using Ring = GridPatch::Ring;
using Set  = GridPatch::Set;

/**
 * @brief Selects the local mixed-cell configuration around a closed vertex fan.
 */
enum class FanRule {
    /**
     * @brief A triangle and pentagon with one intervening quad.
     */
    PENTAGON,

    /**
     * @brief A valence-three and valence-five vertex sharing a side.
     */
    PAIRED,

    /**
     * @brief Two triangles alternating with two quadrilaterals.
     */
    ALTERNATING
};

/**
 * @brief Keeps the lowest-cost valid octagonal replacement at one fan center.
 */
struct Octagon {
    /**
     * @brief Original and replacement cells, outer loop and new center.
     */
    Ring             run_, rim_;
    GridPatch::Faces quads_;
    Vec              position_{0};
    int              cost_ = std::numeric_limits<int>::max();

    /**
     * @brief Tests a group of consecutive cells against the required valence and normal rules.
     * @param g Adjacency at the beginning of this batch.
     * @param rule Local pattern being replaced.
     * @param center Boundary vertex anchoring the octagon.
     * @param removed Interior vertex to remove in the paired rule.
     * @param run Candidate cells in fan order.
     * @param busy Points altered by an earlier edit in this round.
     */
    void Consider(
        GridStars&  g,
        FanRule     rule,
        Index       center,
        Index       removed,
        const Ring& run,
        const Set&  busy) {
        const bool       pair = rule == FanRule::PAIRED, split = rule == FanRule::ALTERNATING;
        GridStars::Edges hidden;
        auto             rim = g.Boundary(run, center, hidden);
        if (rim.size() != 8 || hidden.size() != (pair ? 5 : run.size() - 1)) {
            return;
        }
        std::unordered_map<Index, int> loss;
        for (auto edge : hidden) {
            const Index a = Index(edge >> 32), b = Index(edge);
            if (a != center && b != center && a != removed && b != removed) {
                return;
            }
            ++loss[a];
            ++loss[b];
        }
        if (pair && (loss[removed] != 3 || busy.contains(removed))) {
            return;
        }
        if (split && std::find(hidden.begin(), hidden.end(), Key(center, rim[4])) == hidden.end()) {
            return;
        }
        int   score = 0, limit = pair ? 1 : 2;
        auto& patch = g.patch_;
        Vec   p(0);
        for (size_t i = 0; i < 8; ++i) {
            auto v = rim[i];
            if (busy.contains(v)) {
                return;
            }
            int old    = int(g.neighbors_[v].size());
            int degree = old - loss[v] + (i % 2 == 0);
            if (rule == FanRule::PENTAGON) {
                if (i % 2 == 0 && degree > 6) {
                    return;
                }
            } else if (degree < 3) {
                return;
            }
            score += std::abs(degree - 4);
            limit += std::abs(old - 4);
            if (i % 2 == 0) {
                p += patch.points_[v];
            }
        }
        if (score >= cost_ || (rule != FanRule::PENTAGON && score > limit)) {
            return;
        }
        p = split ? .5 * (patch.points_[center] + patch.points_[rim[4]]) : .25 * p;
        Vec normal(0);
        for (auto f : run) {
            normal += g.Normal(patch.faces_[f]);
        }
        const Index      newId = Index(patch.points_.size());
        GridPatch::Faces trial;
        for (size_t i = 0; i < 8; i += 2) {
            Ring       row{rim[i], rim[i + 1], rim[(i + 2) % 8]};
            const auto a = patch.points_[row[0]], c = patch.points_[row[2]];
            if (!(glm::dot(normal, g.Normal(row) + glm::cross(c - a, p - a)) > 0)) {
                return;
            }
            row.push_back(newId);
            trial.push_back(std::move(row));
        }
        run_      = run;
        rim_      = std::move(rim);
        position_ = p;
        quads_    = std::move(trial);
        cost_     = score;
    }

    /**
     * @brief Installs the four quads while retaining the original face slots where possible.
     * @param patch Polygon collection to edit.
     * @param busy Set of vertices reserved this round.
     * @param seeds Centers to smooth after all edits.
     */
    void Apply(GridPatch& patch, Set& busy, Set& seeds) {
        if (run_.empty()) {
            return;
        }
        seeds.insert(Index(patch.points_.size()));
        patch.points_.push_back(position_);
        for (size_t i = 0; i < 4; ++i) {
            if (i < run_.size()) {
                patch.faces_[run_[i]] = std::move(quads_[i]);
            } else {
                patch.faces_.push_back(std::move(quads_[i]));
            }
        }
        if (run_.size() > 4) {
            patch.faces_[run_.back()].clear();
        }
        busy.insert(rim_.begin(), rim_.end());
        seeds.insert(rim_.begin(), rim_.end());
    }
};

/**
 * @brief Selects an octagonal run around a single interior fan.
 * @param patch Polygon collection to edit.
 * @param rule Either a separated triangle and pentagon or alternating triangles and quads.
 */
void Retile(GridPatch& patch, FanRule rule) {
    GridStars   g(patch);
    Set         seeds;
    const auto& faces = patch.faces_;
    for (;;) {
        g.Build();
        Set busy;
        for (Index v = 0; v < g.fans_.size(); ++v) {
            size_t n = g.fans_[v].size();
            if (busy.contains(v) || n < 4) {
                continue;
            }
            const auto fan = g.Fan(v);
            if (fan.size() != n) {
                continue;
            }
            Octagon best;
            if (rule == FanRule::PENTAGON) {
                if (n > 6) {
                    continue;
                }
                size_t tri = n, pent = n;
                bool   valid = true;
                for (size_t i = 0; i < n; ++i) {
                    size_t count = faces[fan[i]].size();
                    if (count == 3 && tri == n) {
                        tri = i;
                    } else if (count == 5 && pent == n) {
                        pent = i;
                    } else if (count != 4) {
                        valid = false;
                        break;
                    }
                }
                if (!valid || tri == n || pent == n) {
                    continue;
                }
                const auto gap = (pent + n - tri) % n;
                if (std::min(gap, n - gap) != 2) {
                    continue;
                }
                const auto k = gap <= n - gap ? tri : pent;
                best.Consider(
                    g, rule, v, UINT32_MAX, {fan[k], fan[(k + 1) % n], fan[(k + 2) % n]}, busy);
            } else if (n >= 5) {
                for (size_t i = 0; i < n; ++i) {
                    auto first = faces[fan[i]].size();
                    if (first != 3 && first != 4) {
                        continue;
                    }
                    Ring run;
                    for (size_t j = 0; j < 4; ++j) {
                        auto f = fan[(i + j) % n];
                        if (faces[f].size() != (j % 2 ? 7 - first : first)) {
                            break;
                        }
                        run.push_back(f);
                    }
                    if (run.size() == 4) {
                        best.Consider(g, rule, v, UINT32_MAX, run, busy);
                    }
                }
            }
            best.Apply(patch, busy, seeds);
        }
        if (busy.empty()) {
            break;
        }
    }
    patch.Smooth(&seeds);
}
}

/**
 * @brief Converts an odd-sided pair separated by one quad on a four- to six-valent fan.
 */
void GridPatch::ConvertFans() {
    Retile(*this, FanRule::PENTAGON);
}

/**
 * @brief Combines adjacent three- and five-valent fans containing one triangle each.
 */
void GridPatch::MergeFans() {
    GridStars  g(*this);
    Set        seeds;
    const auto usable = [&](const Ring& fan) {
        size_t count = 0;
        for (auto f : fan) {
            if (faces_[f].size() == 3) {
                ++count;
            } else if (faces_[f].size() != 4) {
                return false;
            }
        }
        return count == 1;
    };
    for (;;) {
        g.Build();
        Set busy;
        for (auto edge : g.Interior()) {
            Index a = Index(edge >> 32), b = Index(edge);
            if (g.neighbors_[a].size() != 3) {
                std::swap(a, b);
            }
            if (g.neighbors_[a].size() != 3 || g.neighbors_[b].size() != 5 || busy.contains(a) ||
                busy.contains(b)) {
                continue;
            }
            auto left = g.Fan(a), right = g.Fan(b);
            if (!usable(left) || !usable(right)) {
                continue;
            }
            const auto [u, w] = g.sides_.at(edge);
            const auto common = [&](Index f) { return f == u || f == w; };
            size_t     k      = 0;
            while (k < 5 && !(common(right[k]) && common(right[(k + 1) % 5]))) {
                ++k;
            }
            if (k == 5 || faces_[right[(k + 3) % 5]].size() != 3) {
                continue;
            }
            Octagon best;
            for (size_t offset : {2, 4}) {
                Ring run = left;
                run.push_back(right[(k + offset) % 5]);
                run.push_back(right[(k + 3) % 5]);
                best.Consider(g, FanRule::PAIRED, b, a, run, busy);
            }
            if (!best.run_.empty()) {
                busy.insert(a);
                best.Apply(*this, busy, seeds);
            }
        }
        if (busy.empty()) {
            break;
        }
        std::erase_if(faces_, [](const Ring& row) { return row.empty(); });
    }
    Finish(seeds);
}

/**
 * @brief Replaces an alternating four-face run at a high-valence vertex.
 */
void GridPatch::SplitFans() {
    Retile(*this, FanRule::ALTERNATING);
}
}
