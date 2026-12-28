/**
 * @file facets.cc
 * @brief Indexes input edges, resolves duplicate winding and propagates a consistent orientation.
 * @details C++20 adaptation of SolidCore meshfit and faceted exchange. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "facets.h"

#include <array>
#include <numeric>

namespace XOS::TS::Solid::Detail::Fit {

/**
 * @brief Builds ordered incidence runs including all crowded edges.
 * @param tris Source triangles with distinct corners.
 * @return Sorted sides retaining the incident triangle and corner.
 */
std::vector<Side> Sides(std::span<const Triangle> tris) {
    std::vector<Side> sides;
    sides.reserve(3 * tris.size());
    for (auto t : tris) {
        for (int k = 0; k < 3; ++k) {
            sides.push_back({Edge(t[k], t[(k + 1) % 3]), Index(sides.size())});
        }
    }
    std::sort(sides.begin(), sides.end(), [](const Side& a, const Side& b) {
        return a.edge_ != b.edge_ ? a.edge_ < b.edge_ : a.use_ < b.use_;
    });
    return sides;
}

/**
 * @brief Preserves source encounter order when cancelling fins or reducing duplicates.
 * @param mesh Welded input and diagnostic counts.
 * @param repair Reduce any nonzero net count to a single facet.
 */
void DropCopies(MeshRepair& mesh, bool repair) {
    using Key             = std::array<Index, 3>;
    auto&            tris = mesh.triangles_;
    std::vector<Key> keys;
    keys.reserve(tris.size());
    for (auto t : tris) {
        auto& key = keys.emplace_back(Key{t.x, t.y, t.z});
        std::sort(key.begin(), key.end());
    }
    std::vector<Index> order(tris.size());
    std::iota(order.begin(), order.end(), 0u);
    std::sort(order.begin(), order.end(), [&](Index a, Index b) {
        return keys[a] != keys[b] ? keys[a] < keys[b] : a < b;
    });
    const auto forward = [&](Index i) {
        const auto t = tris[i];
        const auto a = t.x, b = t.y, c = t.z;
        return (a < b) + (b < c) + (c < a) == 2;
    };
    std::vector<bool> drop(tris.size());
    for (std::size_t i = 0, j; i < order.size(); i = j) {
        j = i + 1;
        while (j < order.size() && keys[order[i]] == keys[order[j]]) {
            ++j;
        }
        if (j == i + 1) {
            continue;
        }
        std::size_t n[2]{};
        for (auto p = i; p < j; ++p) {
            ++n[forward(order[p])];
        }
        const auto  pairs = std::min(n[0], n[1]);
        std::size_t cancel[2]{pairs, pairs};
        for (auto p = i; p < j; ++p) {
            const auto id    = order[p];
            auto&      count = n[forward(id)];
            if (repair) {
                drop[id] = count <= pairs;
                count    = 0;
            } else {
                auto& remaining = cancel[forward(id)];
                if (remaining > 0) {
                    drop[id] = true;
                    --remaining;
                }
            }
        }
    }
    std::size_t out = 0;
    for (std::size_t i = 0; i < tris.size(); ++i) {
        if (!drop[i]) {
            tris[out++] = tris[i];
        }
    }
    mesh.report_.facets_doubled_ += tris.size() - out;
    mesh.report_.triangles_removed_ += tris.size() - out;
    tris.resize(out);
}

/**
 * @brief Walks only paired sides and keeps the first direction on open sheets.
 * @param mesh Detached triangles. Positions remain unchanged.
 * @param closedOnly Require a consistently oriented edge pairing for conversion.
 * @return Connected sheet identifiers in first-facet order.
 */
std::vector<Index> Orient(MeshRepair& mesh, bool closedOnly) {
    auto&                 tris   = mesh.triangles_;
    const auto&           points = mesh.positions_;
    std::vector<Triangle> adjacent(tris.size(), Triangle(kNone));
    {
        const auto sides = Sides(tris);
        for (std::size_t i = 0, j; i < sides.size(); i = j) {
            j = i + 1;
            while (j < sides.size() && sides[j].edge_ == sides[i].edge_) {
                ++j;
            }
            if (j - i != 2) {
                if (closedOnly) {
                    return {};
                }
                continue;
            }
            const auto a = sides[i].use_, b = sides[i + 1].use_;
            adjacent[a / 3][a % 3] = b / 3;
            adjacent[b / 3][b % 3] = a / 3;
        }
    }
    std::vector<Index> groups(tris.size(), kNone), stack, members;
    Index              group = 0;
    for (Index seed = 0; seed < tris.size(); ++seed) {
        if (groups[seed] != kNone) {
            continue;
        }
        if (WorkScope::Cancelled()) {
            return {};
        }
        groups[seed] = group++;
        members.clear();
        stack.push_back(seed);
        bool closed = true;
        while (!stack.empty()) {
            const auto id = stack.back();
            stack.pop_back();
            members.push_back(id);
            const auto t = tris[id];
            for (int k = 0; k < 3; ++k) {
                const auto next = adjacent[id][k];
                if (next == kNone) {
                    closed = false;
                    continue;
                }
                auto&      other = tris[next];
                const auto a = t[k], b = t[(k + 1) % 3];
                const bool same = (other.x == a && other.y == b) ||
                                  (other.y == a && other.z == b) || (other.z == a && other.x == b);
                if (groups[next] != kNone) {
                    if (same) {
                        return {};
                    }
                    continue;
                }
                if (same) {
                    std::swap(other.y, other.z);
                    std::swap(adjacent[next].x, adjacent[next].z);
                }
                groups[next] = groups[seed];
                stack.push_back(next);
            }
        }
        if (!closed) {
            continue;
        }

        /*
         * The first vertex supplies a local origin. Summing in source order keeps the
         * volume sign stable on translated thin sheets.
         */
        std::sort(members.begin(), members.end());
        const auto origin    = points[tris[seed].x];
        double     sixVolume = 0.;
        for (auto id : members) {
            const auto t = tris[id];
            const auto a = t.x, b = t.y, c = t.z;
            sixVolume +=
                glm::dot(points[a] - origin, glm::cross(points[b] - origin, points[c] - origin));
        }
        if (sixVolume < 0.) {
            for (auto id : members) {
                std::swap(tris[id].y, tris[id].z);
            }
        }
    }
    return groups;
}

}
