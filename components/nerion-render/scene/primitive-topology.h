/**
 * @file primitive-topology.h
 * @brief Connectivity of a shareable immutable geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_TOPOLOGY_H
#define NXR_RENDER_SCENE_PRIMITIVE_TOPOLOGY_H

namespace XOS::Nerion {

/**
 * @brief Choose how consecutive vertices or indices form primitives.
 */
enum class PrimitiveTopology {
    /**
     * @brief Independent faces with three vertices each.
     */
    TRIANGLES,
    /**
     * @brief Independent point records constructed from PointVertex.
     */
    POINTS,
    /**
     * @brief Independent line segments with two vertices each.
     */
    LINE_SEGMENTS,
    /**
     * @brief Open polyline through every vertex in sequence.
     */
    LINE_STRIP,
    /**
     * @brief Polyline closed by an implicit segment from the last vertex to the first.
     */
    LINE_LOOP,
    /**
     * @brief Instanced wide segments formed from packed LineSegment records.
     */
    WIDE_LINES,
    /**
     * @brief Instanced Gaussian ellipses projected independently for a camera.
     */
    GAUSSIAN_SPLATS,
};

}  // namespace XOS::Nerion
#endif
