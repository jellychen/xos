/**
 * @file geometry-fields.h
 * @brief Attribute requirements of a compiled material, including layer weight programs.
 */

#ifndef NXR_RENDER_SVM_GEOMETRY_FIELDS_H
#define NXR_RENDER_SVM_GEOMETRY_FIELDS_H

namespace XOS::Nerion {
struct MeshStandardParameters;
class Geometry;
class MeshMaterial;

namespace Detail {

/**
 * @brief Triangle corner weights need the original per-primitive vertex order.
 */
inline constexpr unsigned kParametricFields = 7u << 13;

/**
 * @brief The edge metric uses ordered corners in raster draws and world vertices in paths.
 */
inline constexpr unsigned kWireframeField = 1u << 15;

/**
 * @brief The three tangent components use generated object coordinates.
 */
inline constexpr unsigned kTangentFields = 7u << 16;

/**
 * @brief Vertex curvature is evaluated only for a live pointiness read.
 */
inline constexpr unsigned kPointinessField = 1u << 19;

/**
 * @brief Island identity is constant over each face.
 */
inline constexpr unsigned kIslandField = 1u << 20;

/**
 * @brief Color and alpha are fetched independently from a graph-selected mesh stream.
 */
inline constexpr unsigned kVertexColorFields = 15u << 21;

/**
 * @brief Primary U and V share the UV plane used by ordinary material maps.
 */
inline constexpr unsigned kPrimaryUvFields = 3u << 25;

/**
 * @brief Interpolated primary UV tangent and the signed orientation of its frame.
 * @details Forward vertices use the normalized normal matrix result. Path rays
 * read the unnormalized linear derivative to support both displacement and Tangent.
 */
inline constexpr unsigned kUvTangentFields = 15u << 27;

/**
 * @brief One shared selector for the three components of the undeformed position.
 */
inline constexpr unsigned kRestPositionField = 1u << 31;

/**
 * @brief Match this graph's names to the active stream once per captured draw.
 * @param material Published material before any forward filtering.
 * @param geometry Frozen geometry at submission.
 * @return Zero for automatic tint, one for absent data, two for an unnamed match only,
 * or two plus the one-based graph slot for a named stream.
 */
[[nodiscard]] unsigned VertexColorBinding(
    const MeshMaterial& material,
    const Geometry&     geometry) noexcept;

/**
 * @brief Collect the geometric inputs of a material and its reachable closures.
 * @param material Standard material parameters, or null for a non-graph draw.
 * @return Union of the field masks in all channel and weight programs.
 */
[[nodiscard]] unsigned GeometryFields(const MeshStandardParameters* material) noexcept;

}  // namespace Detail
}  // namespace XOS::Nerion

#endif
