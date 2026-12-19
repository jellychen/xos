/**
 * @file quad-strips.cc
 * @brief Eliminates triangle strips and adjacent pentagons in a provisional chart mesh.
 */

#include "quad-stars.h"

#include <array>

namespace XOS::TS::Detail::Grid {

/**
 * @brief Closes an entire strip at once to avoid accumulating a sliver fan at its first vertex.
 */
void GridPatch::Strips() {
    GridStars                    graph(*this);
    Set                          seeds;
    std::unordered_set<uint64_t> rejected;
    graph.Build();
    for (;;) {
        GridStars::Edges best;
        Set              discard, shorten;
        const auto       trace = [&](Index f, uint64_t edge) {
            constexpr size_t kLimit = 20;

            /*
             * A trace cannot exceed twenty sides. Keep rejected probes on
             * the stack and materialize only the winning path and cell set.
             */
            std::array<Index, kLimit>     traversed;
            std::array<Index, 2 * kLimit> vertices;
            std::array<uint64_t, kLimit>  path;
            size_t                        size = 0;
            while (size < kLimit && (best.empty() || size + 1 < best.size())) {
                const Index x = Index(edge >> 32), y = Index(edge);
                const auto  last = vertices.begin() + 2 * size;
                if (x == y || std::find(vertices.begin(), last, x) != last ||
                    std::find(vertices.begin(), last, y) != last) {
                    return;
                }
                traversed[size]        = f;
                vertices[2 * size]     = x;
                vertices[2 * size + 1] = y;
                path[size++]           = edge;
                const auto [a, b]      = graph.sides_.at(edge);
                if (a == UINT32_MAX) {
                    return;
                }
                const Index other = a == f ? b : a;
                const auto  end   = traversed.begin() + size;
                if (std::find(traversed.begin(), end, other) != end) {
                    return;
                }
                if (other == UINT32_MAX || faces_[other].size() != 4) {
                    discard.clear();
                    discard.insert(traversed.begin(), end);
                    shorten.clear();
                    if (other != UINT32_MAX) {
                        (faces_[other].size() == 3 ? discard : shorten).insert(other);
                    }
                    best.assign(path.begin(), path.begin() + size);
                    return;
                }
                f               = other;
                const auto& row = faces_[f];
                size_t      k   = 0;
                while (k < 4 && Key(row[k], row[(k + 1) % 4]) != edge) {
                    ++k;
                }
                if (k == 4) {
                    return;
                }
                edge = Key(row[(k + 2) % 4], row[(k + 3) % 4]);
            }
        };
        for (Index f = 0; f < faces_.size() && best.size() != 1; ++f) {
            const auto& row = faces_[f];
            if (!GridStars::Simple(row, 3)) {
                continue;
            }
            for (size_t i = 0; i < 3; ++i) {
                auto edge = Key(row[i], row[(i + 1) % 3]);
                if (!rejected.contains(edge)) {
                    trace(f, edge);
                }
            }
        }
        if (best.empty()) {
            break;
        }
        if (!graph.Contract(best, discard, shorten, seeds)) {
            rejected.insert(best.front());
        }
    }
    Finish(seeds);
}

/**
 * @brief Merges a shared edge only when the resulting valence does not exceed six.
 */
void GridPatch::Pentagons() {
    GridStars                    graph(*this);
    Set                          seeds;
    std::unordered_set<uint64_t> rejected;
    graph.Build();
    for (;;) {
        uint64_t choice = UINT64_MAX;
        for (Index f = 0; f < faces_.size(); ++f) {
            const auto& row = faces_[f];
            if (!GridStars::Simple(row, 5)) {
                continue;
            }
            for (size_t i = 0; i < 5; ++i) {
                const auto edge = Key(row[i], row[(i + 1) % 5]);
                const auto pair = graph.sides_.at(edge);
                if (edge >= choice || pair[0] != f || pair[1] == UINT32_MAX ||
                    rejected.contains(edge)) {
                    continue;
                }
                if (!GridStars::Simple(faces_[pair[1]], 5)) {
                    continue;
                }
                const Index a = Index(edge >> 32), b = Index(edge);
                auto        valence = graph.neighbors_[a].size() + graph.neighbors_[b].size() - 2;
                for (auto u : graph.neighbors_[b]) {
                    if (graph.Linked(a, u)) {
                        --valence;
                    }
                }
                if (valence <= 6) {
                    choice = edge;
                }
            }
        }
        if (choice == UINT64_MAX) {
            break;
        }
        const auto [i, j] = graph.sides_.at(choice);
        if (!graph.Contract({choice}, {}, {i, j}, seeds)) {
            rejected.insert(choice);
        }
    }
    Finish(seeds);
}
}
