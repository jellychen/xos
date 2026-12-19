/**
 * @file normals.h
 * @brief Normals for halfedge mesh.
 */

#ifndef TS_SURFACE_ALGORITHMS_NORMALS_H
#define TS_SURFACE_ALGORITHMS_NORMALS_H

#include "base/require.h"
#include "surface/mat-vec.h"
#include "surface/mesh.h"

#include <span>

namespace XOS::TS::Surface {

/**
 * @brief Computes an area vector about a local origin to avoid translation cancellation.
 * @param mesh Inspected mesh with simple rings.
 * @param face Live polygon.
 * @return Unit normal or zero for a singular area vector.
 */
Normal LocalFaceNormal(const Mesh& mesh, Face face);

/**
 * @brief Updates authored normal caches using translation-stable polygon areas.
 * @param mesh Fully inspected working version with validated property types.
 * @return False for an unusable area vector.
 */
[[nodiscard]] bool RefreshNormalCaches(Mesh& mesh);

/**
 * @brief Recomputes existing normal columns without filtering geometric defects.
 * @param mesh Editable mesh with complete face rings and vertex fans.
 * @return False for incompatible property types. Zero-area faces receive a zero vector.
 */
[[nodiscard]] bool RefreshEditNormals(Mesh& mesh);

/**
 * @brief Updates all vertex normals using the incident face geometry.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void VertexNormals(Mesh& mesh);

/**
 * @brief Reuses stored face normals to update vertex normals.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void VertexNormalsIfFaceNormalsValid(Mesh& mesh);

/**
 * @brief Updates the stored normals of all faces.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void FaceNormals(Mesh& mesh);

/**
 * @brief Computes the unit vertex normal from incident faces.
 * @param mesh Read-only surface mesh.
 * @param v Vertex handle in the active mesh.
 * @return Unit normal in model space.
 */
Normal VertexNormal(const Mesh& mesh, Vertex v);

/**
 * @brief Reuses polygon normals while preserving local triangle cross products.
 * @param mesh Read-only surface mesh.
 * @param v Vertex handle in the active mesh.
 * @param polygons Optional face-slot normals for all live nontriangles.
 * @return Angle-weighted unit normal, or zero on an isolated vertex.
 */
Normal VertexNormalWithCache(const Mesh& mesh, Vertex v, std::span<const Normal> polygons);

/**
 * @brief Computes a vertex normal using the stored face normals.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param v Vertex handle in the active mesh.
 * @return Vertex normal if face normals valid.
 */
Normal VertexNormalIfFaceNormalsValid(Mesh& mesh, Vertex v);

/**
 * @brief Computes a vertex normal using the stored face normals.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param v Vertex handle in the active mesh.
 * @param facesNormal Faces normal.
 * @return Vertex normal if face normals valid.
 */
Normal
VertexNormalIfFaceNormalsValid(Mesh& mesh, Vertex v, const FaceProperty<Normal>& facesNormal);

/**
 * @brief Evaluates the oriented unit normal of a polygon.
 * @param mesh Read-only surface mesh.
 * @param f Face handle in the active mesh.
 * @return Unit normal in model space.
 */
Normal FaceNormal(const Mesh& mesh, Face f);

/**
 * @brief Evaluates the normal at a face corner using the specified crease policy.
 * @param mesh Read-only surface mesh.
 * @param h Halfedge handle in the active mesh.
 * @param creaseAngle Crease angle.
 * @return Corner normal.
 */
Normal CornerNormal(const Mesh& mesh, Halfedge h, Scalar creaseAngle);

}

#endif
