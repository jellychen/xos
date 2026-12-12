/**
 * @file
 * @brief Samples elevated mesh edges with material rising on both sides.
 */

#include "sample-ridges.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <glm/geometric.hpp>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Samples connected ridges by arc length so face subdivision does not increase contact
 * loads.
 * @param edges Candidate ridge edges with welded vertex indices.
 * @param vertices Positions in local coordinates.
 * @param pitch Maximum contact spacing along a ridge.
 * @param stop Cancellation token.
 * @param points Destination for independent mesh contact sites.
 * @return Failure or NONE.
 */
SliceError SampleRidges(
    std::span<const std::array<std::uint32_t, 2>> edges,
    std::span<const glm::dvec3>                   vertices,
    double                                        pitch,
    StopToken                                     stop,
    std::vector<glm::dvec3>&                      points) {
    std::unordered_map<std::uint32_t, std::vector<std::size_t>> incident;
    for (std::size_t i = 0; i < edges.size(); ++i) {
        for (auto vertex : edges[i]) {
            incident[vertex].push_back(i);
        }
    }
    std::vector<bool> used(edges.size());
    // Start open chains at their ends first, then handle any closed degree-two loops.
    for (bool loops : {false, true}) {
        for (std::size_t i = 0; i < edges.size(); ++i) {
            if (used[i]) {
                continue;
            }
            auto vertex = edges[i][0];
            if (!loops && incident.at(vertex).size() == 2) {
                vertex = edges[i][1];
                if (incident.at(vertex).size() == 2) {
                    continue;
                }
            }
            std::vector<std::uint32_t> chain{vertex};
            std::vector<double>        distances{0.0};
            auto                       edge = i;
            while (!used[edge]) {
                if (stop.stop_requested()) {
                    return {ErrorCode::CANCELLED, "Cancelled while sampling a sharp ridge."};
                }
                used[edge]      = true;
                const auto next = edges[edge][edges[edge][0] == vertex ? 1 : 0];
                distances.push_back(
                    distances.back() + glm::length(vertices[next] - vertices[vertex]));
                chain.push_back(next);
                vertex            = next;
                const auto& links = incident.at(vertex);
                if (links.size() != 2) {
                    break;
                }
                edge = links[links[0] == edge ? 1 : 0];
            }
            const double count = std::max(1.0, std::ceil(distances.back() / pitch));
            if (points.size() > 200000 || count > 200000 - points.size()) {
                return {ErrorCode::RESOURCE_LIMIT, "Mesh support feature budget exceeded."};
            }
            std::size_t k = 1;
            for (std::size_t j = 0; j < static_cast<std::size_t>(count); ++j) {
                const double at = distances.back() * ((j + 0.5) / count);
                while (k + 1 < distances.size() && distances[k] < at) {
                    ++k;
                }
                const double t = (at - distances[k - 1]) / (distances[k] - distances[k - 1]);
                points.push_back(
                    vertices[chain[k - 1]] + t * (vertices[chain[k]] - vertices[chain[k - 1]]));
            }
        }
    }
    return {};
}

}
