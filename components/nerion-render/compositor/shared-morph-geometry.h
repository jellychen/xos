/**
 * @file shared-morph-geometry.h
 * @brief Retain deformed vertex streams for batches sharing a Morph pose.
 */

#ifndef NXR_RENDER_COMPOSITOR_SHARED_MORPH_GEOMETRY_H
#define NXR_RENDER_COMPOSITOR_SHARED_MORPH_GEOMETRY_H

#include "../adapter/draw.h"

#include <list>

namespace XOS::Nerion::Detail {

/**
 * @brief Replace repeated vertex-shader deformation with one immutable raster stream.
 * @details Run after all passes have finished recording. The original scene geometry remains
 * authoritative for culling, ordering and scene-space effects.
 */
class SharedMorphGeometry final {
public:

    /**
     * @brief Replace large runs of compatible packets and keep their exact draw intervals.
     * @param draws Completed frame packets owned by the compositor.
     */
    void Prepare(std::span<Draw> draws);

private:

    /**
     * @brief Retain one result by source identity and exact packed influence values.
     */
    struct Entry {
        /**
         * @brief Lifetime token for the source geometry without prolonging its lifetime.
         */
        std::weak_ptr<const Geometry> source_;

        /**
         * @brief Snapshot key, including any authored base color prefix.
         */
        std::vector<glm::uvec4> records_;

        /**
         * @brief Resolved geometry, or null for a pose requiring the device's arithmetic.
         */
        std::shared_ptr<const Geometry> geometry_;

        /**
         * @brief Bytes of the retained index and vertex data and their influence key.
         */
        std::size_t bytes_;
    };

    /**
     * @brief Resolve the pose or return its most recent retained result.
     * @param source Original input geometry for this batch.
     * @param records Exact active packed influence sequence.
     * @return Geometry ready for native upload, or null for the original GPU path.
     */
    [[nodiscard]] std::shared_ptr<const Geometry> Resolve(
        const std::shared_ptr<const Geometry>& source,
        std::span<const glm::uvec4>            records);

    /**
     * @brief Substitutions ordered from most recently used to least recently used.
     */
    std::list<Entry> entries_;

    /**
     * @brief Total charged bytes in entries independent of in-flight frame ownership.
     */
    std::size_t bytes_{};
};

}  // namespace XOS::Nerion::Detail
#endif
