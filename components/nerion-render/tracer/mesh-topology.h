/**
 * @file mesh-topology.h
 * @brief Generate graph inputs derived from the connectivity of an authored triangle mesh.
 */

#ifndef NXR_RENDER_TRACER_MESH_TOPOLOGY_H
#define NXR_RENDER_TRACER_MESH_TOPOLOGY_H

#include "trace-cancellation.h"

#include <glm/vec2.hpp>

#include <mutex>
#include <span>
#include <vector>

namespace XOS::Nerion {
class Geometry;

namespace Detail {

/**
 * @brief Share lazily computed attributes among draws of one immutable mesh version.
 */
class MeshTopology final {
public:

    /**
     * @brief Compute requested curvature and connected-component attributes in object space.
     * @param geometry Local mesh after applying morph targets.
     * @param fields Live selector bits from the SVM program.
     * @param result One pair of pointiness and island value per mesh vertex.
     * @param stop Cancellation token for large surface scans.
     * @throws std::invalid_argument If the output does not match the triangle mesh.
     */
    static void Resolve(
        const Geometry&      geometry,
        unsigned             fields,
        std::span<glm::vec2> result,
        TraceStopToken       stop);

private:

    /**
     * @brief Protect publication when two jobs request different attributes concurrently.
     */
    std::mutex mutex_;

    /**
     * @brief Only completed passes are marked ready. A cancelled pass can be retried.
     */
    unsigned               ready_{};
    std::vector<glm::vec2> values_;
};

}  // namespace Detail
}  // namespace XOS::Nerion

#endif
