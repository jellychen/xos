/**
 * @file pipe-geometry.h
 * @brief Prepares pipe paths, sweeps tubes and joins their terminal rings.
 * @details Adapted from SolidCore form_pipe. See solid/NOTICE.
 */

#ifndef TS_SOLID_PIPE_PIPE_GEOMETRY_H
#define TS_SOLID_PIPE_PIPE_GEOMETRY_H

#include "junction-port.h"
#include "pipe-chord.h"
#include "prepared-paths.h"
#include "swept-cage.h"

#include <optional>
#include <utility>

namespace XOS::TS::Solid {

/**
 * @brief Stateless control-cage operations. All input views are borrowed for one call.
 */
class PipeGeometry {
public:

    /**
     * @brief Read-only centerline with coordinates in model units.
     */
    using Path = std::span<const glm::dvec3>;

    /**
     * @brief Centerline and forward traversal flag.
     */
    using OrientedPath = std::pair<Path, bool>;

    /**
     * @brief Removes repeated samples and shares nearby endpoints in source order.
     * @param paths One to 128 chains with at most 32768 samples in total.
     * @return An independently owned network or no value for invalid paths.
     */
    [[nodiscard]] static std::optional<PreparedPaths> PrepareNetwork(std::span<const Path> paths);

    /**
     * @brief Allocates intervals to the widest segment chain and interpolates along arc length.
     * @param paths Ordered pairs of path views and forward traversal flags.
     * @param average Target intervals per chain, from one through twenty.
     * @param minimum Minimum number of intervals, up to three.
     * @return One sampled chain without repeated joints, or no value for invalid input.
     */
    [[nodiscard]] static std::optional<std::vector<glm::dvec3>>
    Sample(std::span<const OrientedPath> paths, std::size_t average, std::size_t minimum);

    /**
     * @brief Computes a common cutback from the narrowest angle and largest diameter.
     * @param chords Up to six terminal chords.
     * @return Cutback in model units, zero for an empty set, or no value on refusal.
     */
    [[nodiscard]] static std::optional<double> Clearance(
        std::span<const PipeChord> chords) noexcept;

    /**
     * @brief Shortens a polyline by the two arc distances, retaining strictly interior samples.
     * @param points Centerline samples.
     * @param start Start cutback.
     * @param end End cutback.
     * @return Trimmed samples or no value if the cuts are invalid or consume at least 90 percent.
     */
    [[nodiscard]] static std::optional<std::vector<glm::dvec3>>
    Trim(std::span<const glm::dvec3> points, double start, double end);

    /**
     * @brief Orients a terminal tangent away from a junction without rescaling it.
     * @param tangent Forward direction along the branch.
     * @param end Terminal index, zero at the start and one at the end.
     * @return Outgoing vector or no value for an invalid tangent or terminal.
     */
    [[nodiscard]] static std::optional<glm::dvec3> OutwardPort(
        glm::dvec3  tangent,
        std::size_t end) noexcept;

    /**
     * @brief Builds a control cage using transported circular sections and optional square-grid
     * caps.
     * @param points Centerline samples, including the repeated endpoint of a closed path.
     * @param radius Tube radius in model units.
     * @param density Number of intervals per octant, one through twelve.
     * @param closed Whether to close the side strips across the final seam.
     * @param caps Whether to close each open terminal.
     * @return Control cage or no value on refusal. This does not certify an embedded solid.
     */
    [[nodiscard]] static std::optional<SweptCage> Sweep(
        std::span<const glm::dvec3> points,
        double                      radius,
        std::size_t                 density,
        bool                        closed,
        std::array<bool, 2>         caps);

    /**
     * @brief Connects three to six existing rims with a shared quadrilateral junction.
     * @param points Existing cage controls.
     * @param faces Existing face count for the editing budget.
     * @param center Junction center.
     * @param ports Branch directions, radii and oriented control rings.
     * @param density Number of intervals per octant, one through twelve.
     * @return Only new controls and faces indexed in the combined cage, or no value on refusal.
     */
    [[nodiscard]] static std::optional<CagePiece> Junction(
        std::span<const glm::dvec3>   points,
        std::size_t                   faces,
        glm::dvec3                    center,
        std::span<const JunctionPort> ports,
        std::size_t                   density);
};

}

#endif
