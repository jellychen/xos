/**
 * @file misc.h
 * @brief Misc for halfedge mesh.
 */

#ifndef TS_SURFACE_ALGORITHMS_MISC_H
#define TS_SURFACE_ALGORITHMS_MISC_H

#include "base/require.h"
#include "surface/mat-vec.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface {

/*
 * \addtogroup algorithms.
 */

/**
 * @brief Clamp cotangent values as if angles are in [3, 177].
 * @param v Component value.
 * @return Clamp cot.
 */
inline Scalar ClampCot(const Scalar v) {
    /*
     * 3 degrees.
     */
    const auto bound = Scalar(19.1);
    return (v < -bound ? -bound : (v > bound ? bound : v));
}

/**
 * @brief Clamp cosine values as if angles are in [3, 177].
 * @param v Component value.
 * @return Clamp cos.
 */
inline Scalar ClampCos(const Scalar v) {
    /*
     * 3 degrees.
     */
    const auto bound = Scalar(0.9986);
    return (v < -bound ? -bound : (v > bound ? bound : v));
}

/**
 * @brief Compute angle between two (un-normalized) vectors.
 * @param v0 First vertex.
 * @param v1 Second vertex.
 * @return Opening angle in radians.
 */
inline Scalar Angle(const Point& v0, const Point& v1) {
    return atan2(Norm(Cross(v0, v1)), Dot(v0, v1));
}

/**
 * @brief Compute sine of angle between two (un-normalized) vectors.
 * @param v0 First vertex.
 * @param v1 Second vertex.
 * @return Computed scalar.
 */
inline Scalar Sin(const Point& v0, const Point& v1) {
    return Norm(Cross(v0, v1)) / (Norm(v0) * Norm(v1));
}

/**
 * @brief Compute cosine of angle between two (un-normalized) vectors.
 * @param v0 First vertex.
 * @param v1 Second vertex.
 * @return Computed scalar.
 */
inline Scalar Cos(const Point& v0, const Point& v1) {
    return Dot(v0, v1) / (Norm(v0) * Norm(v1));
}

/**
 * @brief Compute cotangent of angle between two (un-normalized) vectors.
 * @param v0 First vertex.
 * @param v1 Second vertex.
 * @return Cotan.
 */
inline Scalar Cotan(const Point& v0, const Point& v1) {
    return ClampCot(Dot(v0, v1) / Norm(Cross(v0, v1)));
}

/**
 * @brief Compute area of a triangle given by three points.
 * @param p0 Point in model coordinates.
 * @param p1 Point in model coordinates.
 * @param p2 Point in model coordinates.
 * @return Triangle area.
 */
Scalar GetTriangleArea(const Point& p0, const Point& p1, const Point& p2);

/**
 * @brief Compute area of face f. Computes standard area for triangles and norm of vector area for
 * other polygons.
 * @param mesh Read-only surface mesh.
 * @param f Face handle in the active mesh.
 * @return Area in square model units.
 */
Scalar FaceArea(const Mesh& mesh, Face f);

/**
 * @brief Compute the surface area of mesh (as sum of face areas).
 * @param mesh Read-only surface mesh.
 * @return Surface area.
 */
Scalar SurfaceArea(const Mesh& mesh);

/**
 * @brief Compute (barycentric) Voronoi area of vertex v.
 * @param mesh Read-only surface mesh.
 * @param v Vertex handle in the active mesh.
 * @return Voronoi area.
 */
Scalar VoronoiArea(const Mesh& mesh, Vertex v);

/**
 * @brief Compute mixed Voronoi area of a vertex.
 * @details This version is preferred for irregular triangles with obtuse angles. See
 * meyer_2003_discrete for details.
 * @pre Input mesh needs to be a triangle mesh.
 * @param mesh Read-only surface mesh.
 * @param v Vertex handle in the active mesh.
 * @return Voronoi area mixed.
 */
Scalar VoronoiAreaMixed(const Mesh& mesh, Vertex v);

/**
 * @brief Compute area assigned to edge e (a face with n edges assigns 1/n of its area to each
 * edge).
 * @param mesh Read-only surface mesh.
 * @param e Edge handle in the active mesh.
 * @return Edge area.
 */
Scalar EdgeArea(const Mesh& mesh, Edge e);

/**
 * @brief Compute the volume of a mesh.
 * @details See zhang_2002_efficient for details.
 * @pre Input mesh needs to be a triangle mesh. \throw InvalidInputException if the input
 * precondition is violated.
 * @param mesh Read-only surface mesh.
 * @return Signed volume in cubic model units.
 */
Scalar Volume(const Mesh& mesh);

/**
 * @brief Compute barycenter/centroid of a face.
 * @param mesh Read-only surface mesh.
 * @param f Face handle in the active mesh.
 * @return Arithmetic mean of the positions.
 */
Point Centroid(const Mesh& mesh, Face f);

/**
 * @brief Barycenter/centroid of mesh, computed as area-weighted mean of vertices.
 * @param mesh Read-only surface mesh.
 * @return Arithmetic mean of the positions.
 */
Point Centroid(const Mesh& mesh);

/**
 * @brief Compute dual of a mesh.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @warning Changes the mesh in place. All properties are cleared.
 */
void Dual(Mesh& mesh);

/**
 * @brief Compute the cotangent weight for edge e.
 * @pre Input mesh needs to be a triangle mesh.
 * @param mesh Read-only surface mesh.
 * @param e Edge handle in the active mesh.
 * @return Cotan weight.
 */
double CotanWeight(const Mesh& mesh, Edge e);

/**
 * @brief Compute Laplace vector for vertex v (normalized by Voronoi area).
 * @pre Input mesh needs to be a triangle mesh.
 * @param mesh Read-only surface mesh.
 * @param v Vertex handle in the active mesh.
 * @return Laplace.
 */
Point Laplace(const Mesh& mesh, Vertex v);

/**
 * @brief Compute the distance of a point p to a line segment given by points (v0,v1).
 * @param p Point in model coordinates.
 * @param v0 First vertex.
 * @param v1 Second vertex.
 * @param nearestPoint Nearest point.
 * @return Dist point line segment.
 */
Scalar DistPointLineSegment(const Point& p, const Point& v0, const Point& v1, Point& nearestPoint);

/**
 * @brief Compute the distance of a point p to the triangle given by points (v0, v1, v2).
 * @param p Point in model coordinates.
 * @param v0 First vertex.
 * @param v1 Second vertex.
 * @param v2 Third vertex.
 * @param nearestPoint Nearest point.
 * @return Dist point triangle.
 */
Scalar DistPointTriangle(
    const Point& p,
    const Point& v0,
    const Point& v1,
    const Point& v2,
    Point&       nearestPoint);

}

#endif
