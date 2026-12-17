/**
 * @file uv.h
 * @brief Independent polygon parameterization API using face-corner output buffers.
 */

#ifndef TS_UNFOLD_UV_H
#define TS_UNFOLD_UV_H

#include <cstddef>
#include <cstdint>
#include <memory>

namespace XOS::TS {
namespace Detail {
struct UnwrapData;
}

/**
 * @brief Unwraps one mesh at a time. Each instance owns topology and solver state.
 * @details GeoBegin clears the preceding mesh. Submit faces and seam edges in either
 * order, call GeoEnd, then Solve. Only the UV output pairs must survive through Flush.
 */
class UV final {
public:

    using KEY = std::uint32_t;
    using Key = KEY;

    /**
     * @brief Initializes the UV with its default state.
     */
    UV();

    /**
     * @brief Releases the resources held by this UV.
     */
    ~UV();

    /**
     * @brief Initializes the UV with its default state.
     */
    UV(UV&&) noexcept;

    /**
     * @brief Assigns the supplied state to this instance.
     * @return Reference to the updated instance.
     */
    UV& operator=(UV&&) noexcept;

    /**
     * @brief Initializes the UV with its default state.
     */
    UV(const UV&) = delete;

    /**
     * @brief Assigns the supplied state to this instance.
     * @return Reference to the updated instance.
     */
    UV& operator=(const UV&) = delete;

    /**
     * @brief Starts a new unwrap and discards the previous topology.
     * @param aspectY Aspect y.
     */
    void GeoBegin(float aspectY = 1);

    /**
     * @brief Adds a polygon using the original unpinned face interface.
     * @param faceHandle Application face identifier.
     * @param count Number of corners.
     * @param keys Shared vertex identifiers.
     * @param coordinates Pointer to each corner position.
     * @param uv Pointer to each writable UV pair.
     */
    void GeoAddFace(
        KEY           faceHandle,
        size_t        count,
        const KEY*    keys,
        const float** coordinates,
        float**       uv);

    /**
     * @brief Copies a polygon and borrows the destinations of its per-corner coordinates.
     * @param faceHandle Unique face identifier.
     * @param count Number of corners in boundary order.
     * @param keys Vertex identifiers, shared across neighboring polygons.
     * @param coordinates Array of pointers to XYZ triples.
     * @param uv Writable UV pairs containing initial coordinates and pin positions.
     * @param weights Optional positive weights for conformal fitting.
     * @param pins Optional fixed corners. Distinct positions on one vertex create a cut.
     * @param selected Optional mask controlling relaxation.
     * @throws std::invalid_argument For missing, non-finite or inconsistent input.
     */
    void GeoAddFaceWithPins(
        Key                 faceHandle,
        size_t              count,
        const Key*          keys,
        const float* const* coordinates,
        float* const*       uv,
        const float*        weights  = nullptr,
        const bool*         pins     = nullptr,
        const bool*         selected = nullptr);

    /**
     * @brief Marks a vertex pair as an explicit cut.
     * @param keys Vertex identifiers in face order.
     */
    void GeoSetSeam(KEY keys[2]);

    /**
     * @brief Resolves explicit and implicit seams and constructs the UV charts.
     * @param fillHoles Flag controlling fill holes.
     * @param topologyFromUvs Flag controlling topology from uvs.
     */
    void GeoEnd(bool fillHoles = false, bool topologyFromUvs = false);

    /**
     * @brief Publishes the unwrap using the original four switches and defaults.
     * @param abf Optimize triangle angles.
     * @param average Match chart densities.
     * @param scaleUv Apply directional scaling during averaging.
     * @param normalization Pack the result.
     */
    void
    Solve(bool abf = true, bool average = true, bool scaleUv = true, bool normalization = true);

    /**
     * @brief Solves all islands and publishes only a complete finite result.
     * @param abf Fit triangle angles before least-squares conformal reconstruction.
     * @param average Equalize surface area density across unpinned charts.
     * @param scaleUv Correct directional stretch before averaging area.
     * @param normalization Pack unpinned islands into the atlas.
     * @return True if all nonempty charts were solved.
     */
    bool
    TrySolve(bool abf = true, bool average = true, bool scaleUv = true, bool normalization = true);

    /**
     * @brief Relaxes the current parameterization with fixed boundary constraints.
     * @param iterations Number of update passes.
     * @param blend Blend.
     * @return True if the requested operation succeeds.
     */
    bool Relax(unsigned iterations = 1, double blend = 1.0);

    /**
     * @brief Writes the last complete UVsolution to the borrowed output pairs.
     */
    void Flush() const;

    /**
     * @brief Restores the corner coordinates recorded during face submission.
     */
    void Restore() const;

    /**
     * @brief Reports the number of constructed UV islands.
     * @return Number of chart in the active range.
     */
    [[nodiscard]] size_t ChartCount() const noexcept;

    /**
     * @brief Reports skipped or unsolved UV islands.
     * @return Number of failed in the active range.
     */
    [[nodiscard]] size_t FailedCount() const noexcept;

private:

    /**
     * @brief Backing storage for the current instance.
     */
    std::unique_ptr<Detail::UnwrapData> data_;
};
}

#endif
