/**
 * @file maximum-flow.cc
 * @brief Routes integer grid corrections through a level graph with iterative blocking paths.
 */

#include "maximum-flow.h"

#include <algorithm>
#include <limits>
#include <queue>
#include <stdexcept>

namespace XOS::TS::Base {

/**
 * @brief Starts an empty network without reusing residual capacities.
 * @param count Vertex count including both terminals.
 * @throws std::invalid_argument If the network cannot hold distinct terminals.
 */
void MaximumFlow::Reset(int count) {
    if (count < 2) {
        throw std::invalid_argument("A flow network requires two terminals");
    }
    outgoing_.assign(count, {});
    destinations_.clear();
    residual_.clear();
    forward_.clear();
}

/**
 * @brief Stores each pair consecutively so XOR with one finds the opposite edge.
 * @param from Forward tail.
 * @param to Forward head.
 * @param forward Forward capacity.
 * @param reverse Reverse capacity.
 * @throws std::invalid_argument If an endpoint or capacity is invalid.
 */
void MaximumFlow::AddArc(int from, int to, int forward, int reverse) {
    if (from < 0 || to < 0 || static_cast<std::size_t>(from) >= outgoing_.size() ||
        static_cast<std::size_t>(to) >= outgoing_.size() || forward < 0 || reverse < 0) {
        throw std::invalid_argument("Invalid residual arc");
    }
    const auto edge = destinations_.size();
    outgoing_[from].push_back(edge);
    outgoing_[to].push_back(edge + 1);
    destinations_.insert(destinations_.end(), {to, from});
    residual_.insert(residual_.end(), {forward, reverse});
    forward_.push_back(forward);
}

/**
 * @brief Sends a blocking flow through each breadth-first layer graph.
 * @return Additional units delivered to the sink, zero when no path exists.
 * @throws std::overflow_error If the solution exceeds the remesher's integer range.
 */
int MaximumFlow::Compute() {
    return Augment({});
}

/**
 * @brief Updates vertex potentials and saturates the shortest paths in each distance phase.
 * @param costs Nonnegative costs of the original forward arcs.
 * @return Maximum flow at the minimum attainable cost.
 * @throws std::invalid_argument If the initial network is incompatible with Dijkstra's algorithm.
 * @throws std::overflow_error If the total flow exceeds the integer range.
 */
int MaximumFlow::ComputeMinimumCost(std::span<const int> costs) {
    if (costs.size() != forward_.size()) {
        throw std::invalid_argument("Expected one cost per arc");
    }

    for (size_t i = 0; i < costs.size(); ++i) {
        if (costs[i] < 0 || residual_[i * 2 + 1] != 0 || residual_[i * 2] != forward_[i]) {
            throw std::invalid_argument(
                "Expected an unused forward network with nonnegative costs");
        }
    }
    if (outgoing_.empty()) {
        return 0;
    }
    using Entry = std::pair<long long, int>;

    /*
     * Infinity.
     */
    constexpr auto             kInfinity = std::numeric_limits<long long>::max();
    std::vector<long long>     potential(outgoing_.size()), distance(outgoing_.size());
    std::vector<unsigned char> admissible(residual_.size());
    auto                       reduced = [&](size_t edge) {
        const long long weight = costs[edge / 2];
        return (edge % 2 ? -weight : weight) + potential[destinations_[edge ^ 1]] -
               potential[destinations_[edge]];
    };
    int total = 0;
    for (;;) {
        std::fill(distance.begin(), distance.end(), kInfinity);
        distance[0] = 0;
        std::priority_queue<Entry, std::vector<Entry>, std::greater<>> heap;
        heap.emplace(0, 0);
        while (!heap.empty()) {
            const auto [value, id] = heap.top();
            heap.pop();
            if (value != distance[id]) {
                continue;
            }

            for (const auto edge : outgoing_[id]) {
                if (!residual_[edge]) {
                    continue;
                }
                const auto next      = destinations_[edge];
                const auto candidate = value + reduced(edge);
                if (candidate < distance[next]) {
                    distance[next] = candidate;
                    heap.emplace(candidate, next);
                }
            }
        }
        if (distance.back() == kInfinity) {
            return total;
        }

        for (size_t i = 0; i < potential.size(); ++i) {
            if (distance[i] != kInfinity) {
                potential[i] += distance[i];
            }
        }

        for (size_t i = 0; i < admissible.size(); ++i) {
            admissible[i] = reduced(i) == 0;
        }
        const int added = Augment(admissible);
        if (added > std::numeric_limits<int>::max() - total) {
            throw std::overflow_error("Flow exceeds signed integer range");
        }
        total += added;
    }
}

/**
 * @brief Finds blocking paths iteratively to avoid recursion on long strips.
 * @param admissible Residual arcs with zero reduced cost, or an empty mask for unrestricted flow.
 * @return Increase in terminal flow.
 * @throws std::overflow_error If a blocking flow exceeds the integer range.
 */
int MaximumFlow::Augment(std::span<const unsigned char> admissible) {
    auto usable = [&](size_t edge) {
        return residual_[edge] > 0 && (admissible.empty() || admissible[edge]);
    };
    if (outgoing_.empty()) {
        return 0;
    }

    /*
     * Reuse all traversal storage across phases. Long mesh strips cannot overflow the stack.
     */
    const int                sink = static_cast<int>(outgoing_.size()) - 1;
    std::vector<int>         levels(outgoing_.size());
    std::vector<int>         queue(outgoing_.size());
    std::vector<std::size_t> next(outgoing_.size());
    std::vector<std::size_t> path;
    path.reserve(outgoing_.size());
    int total = 0;
    for (;;) {
        std::fill(levels.begin(), levels.end(), -1);
        levels[0]       = 0;
        queue[0]        = 0;
        std::size_t end = 1;
        for (std::size_t i = 0; i < end && levels[sink] < 0; ++i) {
            const int vertex = queue[i];
            for (auto edge : outgoing_[vertex]) {
                const int target = destinations_[edge];
                if (usable(edge) && levels[target] < 0) {
                    levels[target] = levels[vertex] + 1;
                    queue[end++]   = target;
                }
            }
        }
        if (levels[sink] < 0) {
            return total;
        }

        /*
         * Prune exhausted branches until a new breadth-first search can reach them again.
         */
        std::fill(next.begin(), next.end(), 0);
        int vertex = 0;
        for (;;) {
            if (vertex == sink) {
                long long amount = std::numeric_limits<int>::max();
                for (auto edge : path) {
                    amount = std::min(amount, residual_[edge]);
                }
                if (amount > std::numeric_limits<int>::max() - total) {
                    throw std::overflow_error("Flow exceeds signed integer range");
                }

                for (auto edge : path) {
                    residual_[edge] -= amount;
                    residual_[edge ^ 1] += amount;
                }
                total += static_cast<int>(amount);
                path.clear();
                vertex = 0;
                continue;
            }
            auto&       cursor = next[vertex];
            const auto& edges  = outgoing_[vertex];
            while (cursor < edges.size()) {
                const auto edge = edges[cursor];
                if (usable(edge) && levels[destinations_[edge]] == levels[vertex] + 1) {
                    break;
                }
                ++cursor;
            }
            if (cursor < edges.size()) {
                path.push_back(edges[cursor]);
                vertex = destinations_[path.back()];
            } else if (path.empty()) {
                break;
            } else {
                levels[vertex] = -1;
                vertex         = destinations_[path.back() ^ 1];
                path.pop_back();
            }
        }
    }
}

/**
 * @brief Recovers the original signed flow from remaining forward capacity.
 * @param arc Insertion index of a pair.
 * @return Signed units directed along the original arc.
 * @throws std::out_of_range If the requested pair does not exist.
 */
int MaximumFlow::Flow(std::size_t arc) const {
    return static_cast<int>(forward_.at(arc) - residual_.at(2 * arc));
}

}
