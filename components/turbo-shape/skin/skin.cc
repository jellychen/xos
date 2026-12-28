/**
 * @file skin.cc
 * @brief Runs skinning candidates in isolated, pooled scratch arenas.
 */

#include "skin.h"

#include "mesh.h"
#include "soup/doctor/arena.h"

namespace XOS::TS::Skin {

/**
 * @brief Tries a swept cage first, then bounded reconstruction for overlapping sections.
 * @param graph Borrowed input for this call only.
 * @param options Density and memory limits.
 * @param status Optional destination for the final result code.
 * @return New checked Soup or null if no valid mesh fits the limits.
 */
std::shared_ptr<Soup> Build(const Graph& graph, const Options& options, Status* status) {
    /*
     * The graph index outlives each temporary candidate. Large failed candidates
     * release their private pages before reconstruction allocates a volume.
     */
    Status  local   = Status::INVALID_GRAPH;
    Status& outcome = status ? *status : local;
    outcome         = Status::INVALID_GRAPH;
    SoupDoctor::Detail::Arena scratch;
    Detail::Network           network(graph, scratch.Resource());
    if (!network.Prepare()) {
        return {};
    }
    if (!options.max_bands_ || options.max_faces_ < 4) {
        outcome = Status::LIMIT;
        return {};
    }
    {
        SoupDoctor::Detail::Arena arena;
        Detail::Mesh              cage(arena.Resource());
        outcome = Detail::Sweep(network, options, cage);
        if (outcome == Status::LIMIT) {
            return {};
        }
        if (outcome == Status::CAGE) {
            if (auto result = cage.Publish(network, false)) {
                return result;
            }
            outcome = Status::UNSAFE;
        }
    }
    if (!options.max_samples_) {
        return {};
    }

    /*
     * Alternative grid phases can separate a checkerboard crossing. Never
     * publish a pinched vertex even if the sampling budget has been exhausted.
     */
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        SoupDoctor::Detail::Arena arena;
        Detail::Mesh              mesh(arena.Resource());
        outcome = Detail::Reconstruct(network, options, attempt, mesh);
        if (outcome == Status::LIMIT) {
            return {};
        }
        if (outcome == Status::REBUILT) {
            if (auto result = mesh.Publish(network, true)) {
                return result;
            }
            outcome = Status::UNSAFE;
        }
    }
    return {};
}

}
