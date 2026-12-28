/**
 * @file needles.cc
 * @brief Keeps T-junctions when a collinear needle represents an edge subdivision.
 * @details C++20 adaptation of SolidCore meshfit and faceted exchange. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "supports.h"

#include <deque>
#include <map>
#include <glm/common.hpp>

namespace XOS::TS::Solid::Detail::Fit {

namespace {
/**
 * @brief Stores an oriented longest edge and the middle corner waiting on it.
 */
struct Needle {
    /**
     * @brief Undirected side key, intermediate point, original triangle and nonzero flag.
     */
    Pair     side_;
    Index    middle_;
    Triangle face_;
    bool     restore_;
};

/**
 * @brief Splits an unpaired long edge and wakes slivers waiting on either half.
 * @param tris Nondegenerate triangles after fin removal.
 * @param queue Needles in source order.
 * @return True if subdivision remained bounded and no unsafe index was created.
 */
bool Resolve(std::vector<Triangle>& tris, std::deque<Needle>& queue) {
    std::map<Pair, std::vector<Index>> users;
    const auto                         add = [&](Index id) {
        const auto t = tris[id];
        for (int k = 0; k < 3; ++k) {
            users[Edge(t[k], t[(k + 1) % 3])].push_back(id);
        }
    };
    for (Index i = 0; i < tris.size(); ++i) {
        add(i);
    }
    std::map<Pair, std::vector<Needle>> waiting;
    while (!queue.empty()) {
        const auto needle = queue.front();
        queue.pop_front();
        const auto& use = users[needle.side_];
        if (use.size() != 1) {
            waiting[needle.side_].push_back(needle);
            continue;
        }
        const auto i    = use.front();
        const auto t    = tris[i];
        int        slot = 0;
        for (int k = 0; k < 3; ++k) {
            const auto key = Edge(t[k], t[(k + 1) % 3]);
            if (key == needle.side_) {
                slot = k;
            }
            std::erase(users[key], i);
        }
        const auto a = t[slot], b = t[(slot + 1) % 3], c = t[(slot + 2) % 3], m = needle.middle_;
        if (c == m || tris.size() >= 200000) {
            return false;
        }
        tris[i] = {a, m, c};
        tris.emplace_back(m, b, c);
        add(i);
        add(Index(tris.size() - 1));
        for (auto side : {Edge(a, m), Edge(m, b)}) {
            if (auto item = waiting.extract(side); !item.empty()) {
                queue.insert(queue.end(), item.mapped().begin(), item.mapped().end());
            }
        }
    }
    /*
     * Needles that still have area can close a gap together. Keep them only when
     * every edge they touch will have two uses, including their internal diagonals.
     */
    std::map<Pair, std::size_t> extra;
    std::vector<Triangle>       closing;
    for (const auto& [edge, needles] : waiting) {
        for (auto needle : needles) {
            if (!needle.restore_) {
                continue;
            }
            const auto t = needle.face_;
            closing.push_back(t);
            for (int k = 0; k < 3; ++k) {
                ++extra[Edge(t[k], t[(k + 1) % 3])];
            }
        }
    }
    for (auto [edge, n] : extra) {
        if (users[edge].size() + n != 2) {
            return true;
        }
    }
    tris.insert(tris.end(), closing.begin(), closing.end());
    return true;
}
}

/**
 * @brief Defers skinny triangles until a corresponding long side becomes available.
 * @param mesh Conversion mesh after grid welding.
 * @param tolerance User fitting tolerance in mm.
 * @return True if the remaining triangles are suitable for incidence checks.
 */
bool Prepare(MeshRepair& mesh, double tolerance) {
    const auto& p   = mesh.positions_;
    Point       low = p.front(), high = p.front();
    for (auto v : p) {
        low  = glm::min(low, v);
        high = glm::max(high, v);
    }
    const auto epsilon =
        std::max(1.e-9, std::min(tolerance * .01, std::max(1., glm::length(high - low)) * 1.e-7));
    auto&              tris = mesh.triangles_;
    std::deque<Needle> needles;
    std::size_t        n = 0;
    for (auto t : tris) {
        double length = 0.;
        int    slot   = 0;
        for (int k = 0; k < 3; ++k) {
            const auto d = glm::distance(p[t[k]], p[t[(k + 1) % 3]]);
            if (d >= length) {
                length = d;
                slot   = k;
            }
        }
        const auto area = glm::length(Cross(mesh, t));
        if (area > 1.e-9 && area > epsilon * length) {
            tris[n++] = t;
        } else {
            needles.push_back(
                {Edge(t[slot], t[(slot + 1) % 3]), t[(slot + 2) % 3], t, area > 1.e-9});
        }
    }
    tris.resize(n);
    DropCopies(mesh, false);
    return !tris.empty() && (needles.empty() || Resolve(tris, needles));
}

}
