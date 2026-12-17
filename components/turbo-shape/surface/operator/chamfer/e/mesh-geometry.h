/**
 * @file mesh-geometry.h
 * @brief Mesh geometry for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_E_MESH_GEOMETRY_H
#define TS_SURFACE_OPERATOR_CHAMFER_E_MESH_GEOMETRY_H

#include "surface/mesh.h"

namespace XOS::TS::Surface::Chamfer::E {

/**
 * @brief Converts the input to vec3.
 * @param point Point in model coordinates.
 * @return Computed vec3.
 */
glm::vec3 ToVec3(const Point* point);

/**
 * @brief Converts the input to point.
 * @param point Point in model coordinates.
 * @return Point.
 */
Point ToPoint(const glm::vec3* point);

/**
 * @brief Applies the normalize or zero operation to the current selection.
 * @param vector Vector.
 * @return Normalize or zero.
 */
glm::vec3 NormalizeOrZero(const glm::vec3* vector);

/**
 * @brief Evaluates the oriented unit normal of a polygon.
 * @param mesh Surface mesh borrowed for the operation.
 * @param face Face to process.
 * @return Unit normal in model space.
 */
glm::vec3 FaceNormal(const Mesh* mesh, const Face* face);

/**
 * @brief Applies the face centroid operation to the current selection.
 * @param mesh Surface mesh borrowed for the operation.
 * @param face Face to process.
 * @return Face centroid.
 */
glm::vec3 FaceCentroid(const Mesh* mesh, const Face* face);

/**
 * @brief Applies the face inward direction operation to the current selection.
 * @param mesh Surface mesh borrowed for the operation.
 * @param face Face to process.
 * @param edgeStart Edge start.
 * @param edgeEnd Edge end.
 * @return Face inward direction.
 */
glm::vec3 FaceInwardDirection(
    const Mesh*   mesh,
    const Face*   face,
    const Vertex* edgeStart,
    const Vertex* edgeEnd);

}

#endif
