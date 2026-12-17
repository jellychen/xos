/**
 * @file manifold.cc
 * @brief Checks oriented triangle incidence and connectivity of every vertex link.
 */

#include "manifold.h"

#include "corner-table.h"

namespace XOS::TS {

namespace {

using Detail::NextCorner;

/**
 * @brief Walks each directed corner fan once, starting at the incoming boundary if present.
 * @param input Source mesh.
 * @param closed Require exactly two sides per edge.
 * @param report Optional diagnostics. A null sink enables early rejection.
 * @return True for a complete, connected link at every vertex.
 */
bool Audit(const Tris& input, bool closed, TrisManifoldReport* report) {
    Detail::CornerTable table;
    if (!table.Build(input, report)) {
        return false;
    }
    if (report) {
        report->valid_ = true;
    }
    const auto            count = input.VerticesCount();
    std::vector<uint32_t> across(table.Size(), UINT32_MAX), head(count, UINT32_MAX), degree(count);
    std::vector<bool>     invalid(count);
    const bool            possible = table.Groups([&](auto group) {
        const auto a = group.front();
        if (group.size() == 1) {
            if (report) {
                report->boundary_edges_.push_back(table.Key(a));
            }
            head[table.Id(NextCorner(a))] = NextCorner(a);
            return !closed || report != nullptr;
        }
        if (group.size() != 2 || !table.Opposed(a, group[1])) {
            if (!report) {
                return false;
            }
            const auto key = table.Key(a);
            report->non_manifold_edges_.push_back(key);
            invalid[key[0]] = invalid[key[1]] = true;
        } else {
            const auto b = group[1];
            across[a]    = NextCorner(b);
            across[b]    = NextCorner(a);
        }
        return true;
    });
    if (!possible) {
        return false;
    }

    /*
     * A boundary path must visit all corners starting at its unique terminal
     * side. A closed fan may start at any corner and must return to it.
     */
    for (uint32_t c = 0; c < table.Size(); ++c) {
        const auto v = table.Id(c);
        ++degree[v];
        if (head[v] == UINT32_MAX) {
            head[v] = c;
        }
    }
    bool valid = true;
    for (size_t v = 0; v < count; ++v) {
        if (!degree[v]) {
            if (!report) {
                return false;
            }
            report->isolated_vertices_.push_back(v);
            valid = false;
            continue;
        }
        auto   c       = head[v];
        size_t visited = 0;
        do {
            c = across[c];
            ++visited;
        } while (c != UINT32_MAX && c != head[v] && visited <= degree[v]);
        if (invalid[v] || visited != degree[v]) {
            if (!report) {
                return false;
            }
            valid = false;
            report->non_manifold_vertices_.push_back(v);
        }
    }
    return valid && (!report || report->IsManifold(closed));
}

}

/**
 * @brief Checks incidence and vertex fans without allocating diagnostic selections.
 * @param requireClosed Disallow open edges.
 * @return True for an oriented manifold under the requested policy.
 */
bool Tris::IsManifold(bool requireClosed) const {
    return Audit(*this, requireClosed, nullptr);
}

/**
 * @brief Retains source identifiers of every diagnosed defect.
 * @param input Borrowed triangle data.
 * @return Report with boundary sides and all detected singularities.
 */
TrisManifoldReport TrisManifold::Inspect(const Tris& input) {
    TrisManifoldReport report;
    Audit(input, false, &report);
    return report;
}

}
