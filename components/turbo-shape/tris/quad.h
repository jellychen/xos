/**
 * @file quad.h
 * @brief Exposes synchronous quadrilateral remeshing of a triangle surface.
 */

#ifndef TS_TRIS_QUAD_H
#define TS_TRIS_QUAD_H

#include "base/containers/noncopyable.h"
#include "tris.h"

#include <memory>

namespace XOS::TS {

/**
 * @brief Retains a triangle mesh for repeated remeshing at different resolutions.
 * @details Keep input coordinates unchanged during Convert. Use one instance per concurrent job.
 */
class TrisQuad final : public Base::Noncopyable {
public:

    /**
     * @brief Acquires shared ownership of the source surface.
     * @param tris Non-null input mesh.
     * @throws std::runtime_error If the input is null.
     */
    TrisQuad(std::shared_ptr<Tris> tris);

    /**
     * @brief Borrows this converter without extending its lifetime.
     * @return Pointer valid for the lifetime of this instance.
     */
    [[nodiscard]] TrisQuad* GetPtr() noexcept {
        return this;
    }

    /**
     * @brief Replaces the last conversion result with a quadrilateral mesh.
     * @param targetFaces Positive target number of quads. Topology may change the actual count.
     * @param preserveSharp Whether to constrain creases above sixty degrees.
     * @param preserveBoundary Whether to keep the open boundary constrained.
     * @param adaptiveScale Whether to vary grid spacing with curvature.
     * @param minimumCostFlow Whether to minimize the cost of integer flow assignments.
     * @return True on success. Failure clears the previously published result.
     */
    [[nodiscard]] bool Convert(
        int  targetFaces,
        bool preserveSharp,
        bool preserveBoundary,
        bool adaptiveScale,
        bool minimumCostFlow);

    /**
     * @brief Obtains the last successful result.
     * @return Shared ownership of the output or null if conversion failed or has not run.
     */
    [[nodiscard]] std::shared_ptr<Soup> GetSoup() const;

private:

    /**
     * @brief Source retained across calls and the result of the last conversion.
     */
    std::shared_ptr<Tris> tris_;
    std::shared_ptr<Soup> soup_;
};

}

#endif
