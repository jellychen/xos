/**
 * @file maximum-flow.h
 * @brief Integer flow network for the quad remesher's grid constraints.
 */

#ifndef TS_BASE_GRAPH_MAXIMUM_FLOW_H
#define TS_BASE_GRAPH_MAXIMUM_FLOW_H

#include <cstddef>
#include <span>
#include <vector>

namespace XOS::TS::Base {

/**
 * @brief Builds a directed network with paired forward and reverse capacities.
 * @details Vertex zero supplies flow to the last vertex. Reuse via Reset between networks.
 */
class MaximumFlow final {
public:

    /**
     * @brief Discards all previous arcs and assigns dense vertex IDs.
     * @param count Number of vertices, including both terminals.
     * @throws std::invalid_argument If there are fewer than two vertices.
     */
    void Reset(int count);

    /**
     * @brief Appends a residual pair and records its position for Flow.
     * @param from Source vertex ID.
     * @param to Destination vertex ID.
     * @param forward Nonnegative forward capacity.
     * @param reverse Nonnegative reverse capacity.
     * @throws std::invalid_argument For negative capacities or invalid endpoints.
     */
    void AddArc(int from, int to, int forward, int reverse);

    /**
     * @brief Solves the network in insertion order.
     * @return Total units routed between the terminals.
     * @throws std::overflow_error If the total exceeds the signed integer range.
     */
    [[nodiscard]] int Compute();

    /**
     * @brief Finds a maximum flow of minimum total cost on a freshly constructed network.
     * @param costs Nonnegative forward costs in insertion order, one per arc.
     * @return Number of units routed from the source to the sink.
     * @throws std::invalid_argument For invalid costs or nonzero initial reverse capacity.
     * @throws std::overflow_error If the flow cannot be represented as an integer.
     */
    [[nodiscard]] int ComputeMinimumCost(std::span<const int> costs);

    /**
     * @brief Reads the signed net flow of a forward and reverse pair after solving.
     * @param arc Zero-based insertion index.
     * @return Positive for forward flow and negative for reverse flow.
     * @throws std::out_of_range For an unknown arc.
     */
    [[nodiscard]] int Flow(std::size_t arc) const;

private:

    /**
     * @brief Augments paths consisting entirely of admissible residual arcs.
     * @param admissible Optional mask in residual arc order. Empty enables all arcs.
     * @return Additional flow sent through the selected arcs.
     */
    int Augment(std::span<const unsigned char> admissible);

    /**
     * @brief Outgoing residual edge IDs, adjacent endpoints, and available capacities.
     */
    std::vector<std::vector<std::size_t>> outgoing_;
    std::vector<int>                      destinations_;
    std::vector<long long>                residual_;

    /**
     * @brief Original forward capacities used to recover signed flow.
     */
    std::vector<int> forward_;
};

}

#endif
