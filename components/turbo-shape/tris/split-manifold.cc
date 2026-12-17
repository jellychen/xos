/**
 * @file split-manifold.cc
 * @brief Separates triangle corners and reconnects only compatible directed edge pairs.
 */

#include "manifold.h"

#include "corner-table.h"

namespace XOS::TS {

namespace {

using Detail::CornerTable;
using Detail::NextCorner;
using Sides = std::span<const uint32_t>;

/**
 * @brief Maintains disjoint corner sets with circular member lists for local merge trials.
 */
class Fans final {
public:

    /**
     * @brief Starts with one independent vertex per triangle corner.
     * @param table Grouped source sides borrowed for the lifetime of this operation.
     */
    explicit Fans(const CornerTable& table)
        : table_(table), parent_(table.Size()), link_(table.Size()) {
        std::iota(parent_.begin(), parent_.end(), 0u);
        link_ = parent_;
    }

    /**
     * @brief Stitches regular edges first and handles singular edges by increasing incidence.
     * @param cautious Validate even regular joins when implied stitches previously failed.
     */
    void Stitch(bool cautious) {
        std::vector<Sides> branches;
        table_.Groups([&](Sides sides) {
            if (sides.size() == 2 && table_.Opposed(sides[0], sides[1])) {
                Pair(sides[0], sides[1], cautious);
            } else if (sides.size() > 2) {
                branches.push_back(sides);
            }
            return true;
        });
        if (branches.empty()) {
            return;
        }

        /*
         * Side incidence determines priority. Use the complete edge order
         * for equal-valence ties, then visit opposite corners by column.
         */
        std::vector<size_t>   order;
        std::vector<uint32_t> incidence;
        std::vector<uint32_t> branch;
        singular_.resize(table_.Size());
        table_.Groups([&](Sides sides) {
            order.push_back(order.size());
            incidence.push_back(sides.size());
            if (sides.size() > 2) {
                branch.push_back(order.size() - 1);
                for (auto c : sides) {
                    singular_[c] = true;
                }
            }
            return true;
        });
        std::sort(order.begin(), order.end(), [&](auto a, auto b) {
            return incidence[a] < incidence[b];
        });
        std::vector<uint32_t> sides;
        for (auto id : order) {
            if (incidence[id] <= 2) {
                continue;
            }
            auto group =
                branches[std::lower_bound(branch.begin(), branch.end(), id) - branch.begin()];
            if (group.size() > 128) {
                Large(group);
                continue;
            }
            sides.clear();
            for (auto column : {1u, 2u, 0u}) {
                for (auto c : group) {
                    if (c % 3 == column) {
                        sides.push_back(c);
                    }
                }
            }
            for (size_t i = 0; i < sides.size(); ++i) {
                const auto a = sides[i];
                for (size_t j = i + 1; j < sides.size(); ++j) {
                    const auto b = sides[j];
                    if (table_.Opposed(a, b) && Pair(a, b, true)) {
                        Continue(a);
                        break;
                    }
                }
            }
        }
    }

    /**
     * @brief Follows implied stitches at both ends without recursion or a global mesh copy.
     * @param side Recently joined halfedge.
     */
    void Continue(uint32_t side) {
        pending_.push_back(NextCorner(side));
        pending_.push_back(side);
        while (!pending_.empty()) {
            auto root = Root(pending_.back());
            pending_.pop_back();
            auto c = root;
            incident_.clear();
            do {
                const auto prev = NextCorner(NextCorner(c));
                if (singular_[prev]) {
                    incident_.push_back(prev);
                }
                if (singular_[c]) {
                    incident_.push_back(c);
                }
                c = link_[c];
            } while (c != root);
            bool joined = false;
            for (auto a : incident_) {
                for (auto b : incident_) {
                    if (a != b && table_.Id(NextCorner(a)) == table_.Id(b) &&
                        table_.Opposed(a, b) && Pair(a, b, true)) {
                        pending_.push_back(NextCorner(b));
                        pending_.push_back(b);
                        joined = true;
                        break;
                    }
                }
                if (joined) {
                    break;
                }
            }
        }
    }

    /**
     * @brief Avoids a quadratic search for large radial triangle fans.
     * @param group One high-incidence source edge.
     */
    void Large(Sides group) {
        std::vector<uint32_t> forward, back;

        const auto low = table_.Key(group.front())[0];
        for (auto c : group) {
            (table_.Id(c) == low ? forward : back).push_back(c);
        }
        /*
         * Prefer already connected ends to close complete shells before
         * pairing loose flaps. Limit lookahead on extremely high-valence edges.
         */
        constexpr size_t kLookahead = 32;
        size_t           start      = 0;
        for (int shared : {2, 1, 0}) {
            for (auto& a : forward) {
                if (a == UINT32_MAX) {
                    continue;
                }
                for (size_t j = start; j < std::min(back.size(), start + kLookahead); ++j) {
                    const auto b = back[j];
                    if (!table_.Opposed(a, b)) {
                        continue;
                    }
                    const int same =
                        int(Root(a) == Root(NextCorner(b))) + int(Root(b) == Root(NextCorner(a)));
                    if (same >= shared && Pair(a, b, true)) {
                        std::swap(back[j], back[start++]);
                        a = UINT32_MAX;
                        break;
                    }
                }
            }
            if (start == back.size()) {
                break;
            }
        }
    }

    /**
     * @brief Allocates one slot per connected fan with stable slots for first occurrences.
     * @param vertices Original vertex count.
     * @param indices Complete new corner array.
     * @param source Output vertex provenance in the original domain.
     */
    void Remap(size_t vertices, std::vector<uint32_t>& indices, std::vector<uint32_t>& source) {
        std::vector<uint32_t> first(vertices, UINT32_MAX), slot(table_.Size(), UINT32_MAX);
        for (uint32_t c = 0; c < table_.Size(); ++c) {
            first[table_.Id(c)] = Root(c);
        }
        for (size_t i = 0; i < vertices; ++i) {
            if (first[i] != UINT32_MAX) {
                slot[first[i]] = source.size();
                source.push_back(i);
            }
        }
        indices.resize(table_.Size());
        for (uint32_t c = 0; c < table_.Size(); ++c) {
            auto& id = slot[Root(c)];
            if (id == UINT32_MAX) {
                id = source.size();
                source.push_back(table_.Id(c));
            }
            indices[c] = id;
        }
    }

private:

    /**
     * @brief Compresses parent paths without altering the circular member traversal.
     * @param c Source corner.
     * @return Representative corner.
     */
    uint32_t Root(uint32_t c) {
        while (parent_[c] != c) {
            parent_[c] = parent_[parent_[c]];
            c          = parent_[c];
        }
        return c;
    }

    /**
     * @brief Joins member cycles after the complete trial has passed.
     * @param a First representative.
     * @param b Second representative.
     */
    void Join(uint32_t a, uint32_t b) {
        if (a != b) {
            parent_[std::max(a, b)] = std::min(a, b);
            std::swap(link_[a], link_[b]);
        }
    }

    /**
     * @brief Tries both endpoint identifications before modifying either vertex star.
     * @param a First oriented side.
     * @param b Oppositely oriented side.
     * @param check Test affected vertex links for implied extra edge incidences.
     * @return True for a legal stitch including one already implied by neighboring sides.
     */
    bool Pair(uint32_t a, uint32_t b, bool check) {
        const auto u = Root(a), v = Root(NextCorner(b)), x = Root(b), y = Root(NextCorner(a));
        if (u == v && x == y) {
            return false;
        }
        if (check && (!Compatible(u, v, x, y) || !Compatible(x, y, u, v))) {
            return false;
        }
        Join(u, v);
        Join(x, y);
        return true;
    }

    /**
     * @brief Detects a repeated incoming or outgoing neighbor in a simulated merged fan.
     * @param u First star.
     * @param v Other star of this endpoint.
     * @param x First star at the opposite endpoint.
     * @param y Second star at the opposite endpoint.
     * @return True if every link vertex still has at most one incoming and one outgoing arc.
     */
    bool Compatible(uint32_t u, uint32_t v, uint32_t x, uint32_t y) {
        neighbors_.clear();
        const auto collect = [&](uint32_t first) {
            auto c = first;
            do {
                auto neighbor = NextCorner(c);
                for (unsigned side = 0; side < 2; ++side) {
                    const auto id = Root(neighbor);
                    neighbors_.push_back((uint64_t(id == x ? y : id) << 1) | side);
                    neighbor = NextCorner(neighbor);
                }
                c = link_[c];
            } while (c != first);
        };
        collect(u);
        if (u != v) {
            collect(v);
        }
        std::sort(neighbors_.begin(), neighbors_.end());
        return std::adjacent_find(neighbors_.begin(), neighbors_.end()) == neighbors_.end();
    }

    /**
     * @brief Source keys, representative forest and per-set member cycles.
     */
    const CornerTable&    table_;
    std::vector<uint32_t> parent_, link_;

    /**
     * @brief Reused local link trial encoded as neighbor index and direction.
     */
    std::vector<uint64_t> neighbors_;

    /**
     * @brief High-incidence edge flags and the iterative depth-first search stack.
     */
    std::vector<bool>     singular_;
    std::vector<uint32_t> pending_, incident_;
};

}

/**
 * @brief Rebuilds vertex fans and verifies the published indexing with an independent fan walk.
 * @param input Immutable triangle source.
 * @param sourceVertices Optional provenance populated only on success.
 * @param requireClosed Enforce a closed output without inventing any extra triangles.
 * @return Separate, audited mesh or null when exact shape preservation is impossible.
 */
std::shared_ptr<Tris>
TrisManifold::Split(const Tris& input, std::vector<uint32_t>* sourceVertices, bool requireClosed) {
    CornerTable table;
    if (!table.Build(input)) {
        return {};
    }
    for (bool cautious : {false, true}) {
        auto                  result = std::make_shared<Tris>();
        std::vector<uint32_t> source;
        {
            Fans fans(table);
            fans.Stitch(cautious);
            fans.Remap(input.VerticesCount(), result->indices_, source);
        }
        result->vertices_.reserve(source.size());
        for (auto id : source) {
            result->vertices_.push_back(input.Vertices()[id]);
        }
        if (!result->IsManifold()) {
            continue;
        }
        if (requireClosed && !result->IsManifold(true)) {
            return {};
        }
        if (sourceVertices) {
            *sourceVertices = std::move(source);
        }
        return result;
    }
    return {};
}

}
