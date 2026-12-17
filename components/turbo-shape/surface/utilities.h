/**
 * @file utilities.h
 * @brief Utilities for halfedge mesh.
 */

#ifndef TS_SURFACE_UTILITIES_H
#define TS_SURFACE_UTILITIES_H

#include "base/require.h"
#include "base/math/spatial/aabb/box.h"
#include "base/math/spatial/plane.h"
#include "base/math/spatial/line-oriented.h"
#include "mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Computes the axis-aligned extent of the supplied positions.
 * @param mesh Read-only surface mesh.
 * @return Bounds.
 */
XOS::TS::Math3D::AABB::Box Bounds(const Mesh& mesh);

/**
 * @brief Averages the positions of the selected vertices.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @return Vertices position average.
 */
Point VerticesPositionAverage(Mesh& mesh);

/**
 * @brief Finds the greatest distance from the reference point to the selected vertices.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param point Point in model coordinates.
 * @return Vertices max distance.
 */
Scalar VerticesMaxDistance(Mesh& mesh, const Point& point);

/**
 * @brief Flips the faces.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh> FlipFaces(Mesh& mesh);

/**
 * @brief Finds the smallest polygon area in the mesh.
 * @param mesh Read-only surface mesh.
 * @return Min face area.
 */
Scalar MinFaceArea(const Mesh& mesh);

/**
 * @brief Measures the distance between the two edge endpoints.
 * @param mesh Read-only surface mesh.
 * @param e Edge handle in the active mesh.
 * @return Length of the selected edge in model units.
 */
Scalar EdgeLength(const Mesh& mesh, Edge e);

/**
 * @brief Measures the distance between the two edge endpoints.
 * @param mesh Read-only surface mesh.
 * @param h Halfedge handle in the active mesh.
 * @return Length of the selected edge in model units.
 */
Scalar EdgeLength(const Mesh& mesh, Halfedge h);

/**
 * @brief Computes the arithmetic mean of the mesh edge lengths.
 * @param mesh Read-only surface mesh.
 * @return Mean edge length.
 */
Scalar MeanEdgeLength(const Mesh& mesh);

/**
 * @brief Computes the center of the face vertices.
 * @param mesh Read-only surface mesh.
 * @param f Face handle in the active mesh.
 * @return Face center.
 */
Point FaceCenter(const Mesh& mesh, const Face f);

/**
 * @brief Computes the midpoint of the edge endpoints.
 * @param mesh Read-only surface mesh.
 * @param h Halfedge handle in the active mesh.
 * @return Edge center.
 */
Point EdgeCenter(const Mesh& mesh, const Halfedge h);

/**
 * @brief Computes the midpoint of the edge endpoints.
 * @param mesh Read-only surface mesh.
 * @param e Edge handle in the active mesh.
 * @return Edge center.
 */
Point EdgeCenter(const Mesh& mesh, const Edge e);

/**
 * @brief Tests whether the supplied geometric domains intersect.
 * @param mesh Read-only surface mesh.
 * @param face Face to process.
 * @param line Line in model coordinates.
 * @return True if the requested operation succeeds.
 */
bool DoIntersect(const Mesh& mesh, Face face, const XOS::TS::Math3D::LineOriented& line);

/**
 * @brief Fits a supporting plane to the supplied vertices.
 * @param mesh Read-only surface mesh.
 * @param face Face to process.
 * @return Approximate plane.
 */
XOS::TS::Math3D::Plane ApproximatePlane(const Mesh& mesh, Face face);

/**
 * @brief Computes the faces vertices result for halfedge connectivity.
 * @param mesh Read-only surface mesh.
 * @param faces Faces participating in the operation.
 * @param count Number of entries to process.
 * @return Faces vertices.
 */
std::vector<Vertex> FacesVertices(const Mesh& mesh, const Face* faces, size_t count);

/**
 * @brief Computes the edges vertices result for halfedge connectivity.
 * @param mesh Read-only surface mesh.
 * @param edges Edges participating in the operation.
 * @param count Number of entries to process.
 * @return Edges vertices.
 */
std::vector<Vertex> EdgesVertices(const Mesh& mesh, const Edge* edges, size_t count);

}

#endif
