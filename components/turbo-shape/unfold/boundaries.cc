/**
 * @file boundaries.cc
 * @brief Traces chart boundaries and closes interior loops in order of boundary angle.
 */

#include "unwrap-data.h"
#include "angle.h"

#include <numbers>
#include <stdexcept>
#include <unordered_map>

namespace XOS::TS::Detail {
namespace {

/**
 * @brief Measures the amount of angular space occupied by a triangle at one vertex.
 * @param chart Chart with three-dimensional positions.
 * @param center Vertex at the angle.
 * @param a First neighbor.
 * @param b Second neighbor.
 * @return Unsigned interior angle in radians.
 */
float AngleAt(const Chart& chart, int center, int a, int b) {
    const Position u = chart.positions_[a] - chart.positions_[center];
    const Position v = chart.positions_[b] - chart.positions_[center];
    return CornerAngle<3>(u.cast<float>(), v.cast<float>());
}

/**
 * @brief Seals a hole by advancing the two incident edges at the sharpest free corner.
 * @param chart Receives triangles in reverse boundary orientation.
 * @param loop Boundary vertices in traversal order.
 * @param angles Remaining angle at each boundary vertex.
 * @throws std::invalid_argument Nonmanifold UV boundary.
 */
void FillLoop(Chart& chart, const std::vector<int>& loop, std::vector<float>& angles) {
    const int n = static_cast<int>(loop.size());

    /*
     * Replacing a boundary edge invalidates both neighbors. Removing them immediately
     * preserves the order of equal-angle entries when the boundary is symmetric.
     */
    std::vector<int> heap, slot(n);
    heap.reserve(n);
    auto move = [&](int id, int pos) {
        heap[pos] = id;
        slot[id]  = pos;
    };
    auto less = [&](int i, int j) { return angles[loop[i]] < angles[loop[j]]; };
    auto push = [&](int id) {
        int pos = static_cast<int>(heap.size());
        heap.push_back(id);
        while (pos > 0) {
            const int parent = (pos - 1) / 2;
            if (less(heap[parent], id)) {
                break;
            }
            move(heap[parent], pos);
            pos = parent;
        }
        move(id, pos);
    };
    auto remove = [&](int id) {
        for (int pos = slot[id]; pos > 0; pos = (pos - 1) / 2) {
            move(heap[(pos - 1) / 2], pos);
        }
        const int last = heap.back();
        heap.pop_back();
        if (heap.empty()) {
            return;
        }
        int       pos  = 0;
        const int size = static_cast<int>(heap.size());
        while (2 * pos + 1 < size) {
            int child = 2 * pos + 1;
            if (child + 1 < size && less(heap[child + 1], heap[child])) {
                ++child;
            }
            if (!less(heap[child], last)) {
                break;
            }
            move(heap[child], pos);
            pos = child;
        }
        move(last, pos);
    };
    std::vector<int> left(n), right(n);
    for (int i = 0; i < n; ++i) {
        left[i]  = (i + n - 1) % n;
        right[i] = (i + 1) % n;
        push(i);
    }

    for (int remaining = n; remaining > 2;) {
        const int i = heap.front(), v = loop[i];
        const int a = left[i], b = right[i];
        remove(i);
        remove(a);
        remove(b);
        const int added = static_cast<int>(chart.around_.size());
        chart.triangles_.push_back({v, loop[a], loop[b]});
        chart.around_.resize(added + 3, -1);
        auto connect = [&](int from, int to) {
            chart.around_[(from / 3) * 3 + (from + 1) % 3] = to;
            chart.around_[(to / 3) * 3 + (to + 1) % 3]     = from;
        };
        connect(chart.start_[v], added + 2);
        connect(chart.start_[loop[a]], added);
        if (remaining == 3) {
            connect(chart.start_[loop[b]], added + 1);
        } else {
            chart.start_[loop[a]] = added + 1;
        }
        left[i]  = -1;
        right[a] = b;
        left[b]  = a;
        if (--remaining == 2) {
            break;
        }

        for (int vertex : {loop[a], loop[b]}) {
            float  gap     = std::numbers::pi_v<float>;
            size_t visited = 0;
            for (int e = chart.start_[vertex]; e >= 0; e = chart.around_[e]) {
                if (++visited > chart.triangles_.size()) {
                    throw std::invalid_argument("Nonmanifold UV boundary");
                }
                const auto& tri = chart.triangles_[e / 3];
                gap -= AngleAt(chart, vertex, tri[(e + 1) % 3], tri[(e + 2) % 3]);
                if (chart.around_[e] == chart.start_[vertex]) {
                    break;
                }
            }
            angles[vertex] = gap;
        }
        push(a);
        push(b);
    }
}
}

/**
 * @brief Finds the boundaries.
 * @param chart UV island in solver-local coordinates.
 * @param fillHoles Flag controlling fill holes.
 * @throws std::invalid_argument Nonmanifold UV boundary.
 */
void FindBoundaries(Chart& chart, bool fillHoles) {
    std::unordered_map<std::uint64_t, int> halfedges;
    halfedges.reserve(chart.triangles_.size() * 2);
    chart.around_.assign(chart.triangles_.size() * 3, -1);
    for (size_t f = 0; f < chart.triangles_.size(); ++f) {
        const auto& t = chart.triangles_[f];
        for (int i = 0; i < 3; ++i) {
            const int e         = static_cast<int>(3 * f) + i;
            auto [at, inserted] = halfedges.emplace(EdgeKey(t[i], t[(i + 1) % 3]), e);
            if (inserted) {
                continue;
            }
            const int other                                  = at->second;
            chart.around_[3 * f + (i + 1) % 3]               = other;
            chart.around_[(other / 3) * 3 + (other + 1) % 3] = e;
        }
    }
    std::vector<int> next(chart.positions_.size(), -1), seeds;
    for (size_t f = 0; f < chart.triangles_.size(); ++f) {
        const auto& t = chart.triangles_[f];
        for (int i = 2; i >= 0; --i) {
            if (chart.around_[3 * f + (i + 1) % 3] < 0) {
                next[t[i]]         = t[(i + 1) % 3];
                chart.start_[t[i]] = int(f * 3) + i;
                seeds.push_back(t[i]);
            }
        }
    }
    std::vector<std::vector<int>> loops;
    size_t                        outer   = 0;
    double                        longest = 0;
    for (int seed : seeds) {
        if (next[seed] < 0) {
            continue;
        }
        auto&  loop   = loops.emplace_back();
        double length = 0;
        for (int v = seed; next[v] >= 0;) {
            loop.push_back(v);
            length += (chart.positions_[v] - chart.positions_[next[v]]).norm();
            v = std::exchange(next[v], -1);
        }
        if (length > longest) {
            outer   = loops.size() - 1;
            longest = length;
        }
    }
    chart.boundary_.assign(chart.positions_.size(), false);
    if (loops.empty()) {
        return;
    }
    chart.outer_ = loops[outer];
    std::vector<float> angles;
    const auto         before = chart.triangles_.size();
    if (fillHoles && loops.size() > 1) {
        angles.assign(next.size(), std::numbers::pi_v<float>);
        for (int vertex : seeds) {
            size_t visited = 0;
            for (int e = chart.start_[vertex]; e >= 0; e = chart.around_[e]) {
                if (++visited > chart.triangles_.size()) {
                    throw std::invalid_argument("Nonmanifold UV boundary");
                }
                const auto& tri = chart.triangles_[e / 3];
                angles[vertex] -= AngleAt(chart, vertex, tri[(e + 1) % 3], tri[(e + 2) % 3]);
                if (chart.around_[e] == chart.start_[vertex]) {
                    break;
                }
            }
        }
    }

    for (size_t i = 0; i < loops.size(); ++i) {
        if (fillHoles && i != outer) {
            FillLoop(chart, loops[i], angles);
        } else {
            for (int v : loops[i]) {
                chart.boundary_[v] = true;
            }
        }
    }
    const size_t added = chart.triangles_.size() - before;
    if (added) {
        auto& t = chart.triangles_;
        std::reverse(t.begin() + before, t.end());
        std::rotate(t.begin(), t.begin() + before, t.end());
        auto relocate = [&](int edge) {
            if (edge < 0) {
                return edge;
            }
            const int face = edge / 3;
            return 3 * (face < int(before) ? face + int(added) : int(t.size()) - 1 - face) +
                   edge % 3;
        };
        for (int& first : chart.start_) {
            first = relocate(first);
        }
        auto old = chart.around_;
        for (int e = 0; e < int(old.size()); ++e) {
            chart.around_[relocate(e)] = relocate(old[e]);
        }
    }
}
}
