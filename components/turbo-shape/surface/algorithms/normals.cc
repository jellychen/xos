/**
 * @file normals.cc
 * @brief Normals for halfedge mesh.
 */

#include "normals.h"

#include "surface/property-pages.h"

namespace XOS::TS::Surface {

/**
 * @brief Evaluates the oriented unit normal of a polygon.
 * @param mesh Read-only surface mesh.
 * @param f Face handle in the active mesh.
 * @return Unit normal in model space.
 */
Normal FaceNormal(const Mesh& mesh, Face f) {
    Halfedge h    = mesh.GetHalfedge(f);
    Halfedge hend = h;

    Point p0 = mesh.GetPosition(mesh.ToVertex(h));
    h        = mesh.NextHalfedge(h);
    Point p1 = mesh.GetPosition(mesh.ToVertex(h));
    h        = mesh.NextHalfedge(h);
    Point p2 = mesh.GetPosition(mesh.ToVertex(h));

    if (mesh.NextHalfedge(h) == hend) {
        return Normalize(Cross(p2 -= p1, p0 -= p1));
    } else {
        Normal n(0, 0, 0);

        /*
         * This computes the sum of cross products (area-weighted normals) of triangles generated
         * by inserting the centroid c: sum_i (p_{i} - c) x (p_{i+1} - c).
         */
        for (auto fh : mesh.Halfedges(f)) {
            n += Cross(mesh.GetPosition(mesh.FromVertex(fh)), mesh.GetPosition(mesh.ToVertex(fh)));
        }

        return Normalize(n);
    }
}

/**
 * @brief Computes the unit vertex normal from incident faces.
 * @param mesh Read-only surface mesh.
 * @param v Vertex handle in the active mesh.
 * @return Unit normal in model space.
 */
Normal VertexNormal(const Mesh& mesh, Vertex v) {
    Point nn(0, 0, 0);

    if (!mesh.IsIsolated(v)) {
        const Point p0 = mesh.GetPosition(v);

        Normal n;
        Point  p1, p2;
        Scalar cosine, angle, denom;
        bool   isTriangle;

        for (auto h : mesh.Halfedges(v)) {
            if (!mesh.IsBoundary(h)) {
                p1 = mesh.GetPosition(mesh.ToVertex(h));
                p1 -= p0;
                p2 = mesh.GetPosition(mesh.FromVertex(mesh.PrevHalfedge(h)));
                p2 -= p0;

                /*
                 * Check whether we can robustly compute angle.
                 */
                denom = sqrt(Dot(p1, p1) * Dot(p2, p2));
                if (denom > std::numeric_limits<Scalar>::min()) {
                    cosine = Dot(p1, p2) / denom;
                    if (cosine < -1.0) {
                        cosine = -1.0;
                    } else if (cosine > 1.0) {
                        cosine = 1.0;
                    }
                    angle = acos(cosine);

                    /*
                     * Compute triangle or polygon normal.
                     */
                    isTriangle = (mesh.NextHalfedge(mesh.NextHalfedge(mesh.NextHalfedge(h))) == h);
                    n = isTriangle ? Normalize(Cross(p1, p2)) : FaceNormal(mesh, mesh.GetFace(h));

                    n *= angle;
                    nn += n;
                }
            }
        }

        nn = Normalize(nn);
    }

    return nn;
}

/**
 * @brief Computes a vertex normal using the stored face normals.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param v Vertex handle in the active mesh.
 * @return Vertex normal if face normals valid.
 */
Normal VertexNormalIfFaceNormalsValid(Mesh& mesh, Vertex v) {
    auto fNormal = mesh.EnsureFaceProperty<Normal>("f:normal");
    return VertexNormalIfFaceNormalsValid(mesh, v, fNormal);
}

/**
 * @brief Computes a vertex normal using the stored face normals.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param v Vertex handle in the active mesh.
 * @param fnormal Fnormal.
 * @return Vertex normal if face normals valid.
 */
Normal VertexNormalIfFaceNormalsValid(Mesh& mesh, Vertex v, const FaceProperty<Normal>& fnormal) {
    Point nn(0, 0, 0);

    if (!mesh.IsIsolated(v)) {
        const Point& p0 = mesh.GetPosition(v);

        Normal n;
        Point  p1, p2;
        Scalar cosine, angle, denom;

        for (auto h : mesh.Halfedges(v)) {
            if (!mesh.IsBoundary(h)) {
                p1 = mesh.GetPosition(mesh.ToVertex(h));
                p1 -= p0;
                p2 = mesh.GetPosition(mesh.FromVertex(mesh.PrevHalfedge(h)));
                p2 -= p0;

                /*
                 * Check whether we can robustly compute angle.
                 */
                denom = sqrt(Dot(p1, p1) * Dot(p2, p2));
                if (denom > std::numeric_limits<Scalar>::min()) {
                    cosine = Dot(p1, p2) / denom;
                    if (cosine < -1.0) {
                        cosine = -1.0;
                    } else if (cosine > 1.0) {
                        cosine = 1.0;
                    }
                    angle = acos(cosine);

                    /*
                     * Compute triangle or polygon normal.
                     */
                    n = fnormal[mesh.GetFace(h)];
                    n *= angle;
                    nn += n;
                }
            }
        }

        nn = Normalize(nn);
    }

    return nn;
}

/**
 * @brief Evaluates the normal at a face corner using the specified crease policy.
 * @param mesh Read-only surface mesh.
 * @param h Halfedge handle in the active mesh.
 * @param creaseAngle Crease angle.
 * @return Corner normal.
 */
Normal CornerNormal(const Mesh& mesh, Halfedge h, Scalar creaseAngle) {
    /*
     * Catch the two trivial cases.
     */
    if (creaseAngle < 0.01) {
        return FaceNormal(mesh, mesh.GetFace(h));
    } else if (creaseAngle > 179) {
        return VertexNormal(mesh, mesh.FromVertex(h));
    }

    /*
     * Avoid numerical problems.
     */
    if (creaseAngle < 0.001) {
        creaseAngle = 0.001;
    }

    const Scalar cosCreaseAngle = cos(creaseAngle);
    Point        nn(0, 0, 0);

    if (!mesh.IsBoundary(h)) {
        const Halfedge hend = h;
        const Vertex   v0   = mesh.ToVertex(h);
        const Point    p0   = mesh.GetPosition(v0);

        Point  n, p1, p2;
        Scalar cosine, angle, denom;
        bool   isTriangle;

        /*
         * Compute normal of h's face.
         */
        const Point nf = FaceNormal(mesh, mesh.GetFace(h));

        /*
         * Average over all incident faces.
         */
        do {
            if (!mesh.IsBoundary(h)) {
                p1 = mesh.GetPosition(mesh.ToVertex(mesh.NextHalfedge(h)));
                p1 -= p0;
                p2 = mesh.GetPosition(mesh.FromVertex(h));
                p2 -= p0;

                /*
                 * Compute triangle or polygon normal.
                 */
                isTriangle = (mesh.NextHalfedge(mesh.NextHalfedge(mesh.NextHalfedge(h))) == h);
                n = isTriangle ? Normalize(Cross(p1, p2)) : FaceNormal(mesh, mesh.GetFace(h));

                /*
                 * Check whether normal is within creaseAngle bound.
                 */
                if (Dot(n, nf) >= cosCreaseAngle) {
                    /*
                     * Check whether we can robustly compute angle.
                     */
                    denom = sqrt(Dot(p1, p1) * Dot(p2, p2));
                    if (denom > std::numeric_limits<Scalar>::min()) {
                        cosine = Dot(p1, p2) / denom;
                        if (cosine < -1.0) {
                            cosine = -1.0;
                        } else if (cosine > 1.0) {
                            cosine = 1.0;
                        }
                        angle = acos(cosine);

                        n *= angle;
                        nn += n;
                    }
                }
            }

            h = mesh.OppositeHalfedge(mesh.NextHalfedge(h));
        } while (h != hend);

        nn = Normalize(nn);
    }

    return nn;
}

/**
 * @brief Updates all vertex normals using the incident face geometry.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void VertexNormals(Mesh& mesh) {
    FaceNormals(mesh);
    VertexNormalsIfFaceNormalsValid(mesh);
}

/**
 * @brief Reuses stored face normals to update vertex normals.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void VertexNormalsIfFaceNormalsValid(Mesh& mesh) {
    auto vnormal = mesh.EnsureVertexProperty<Normal>("v:normal");
    auto fnormal = mesh.EnsureFaceProperty<Normal>("f:normal");
    /*
     * Each vertex reads the complete face column and traverses its own fan
     * in the same order regardless of the number of workers.
     */
    Detail::EditPropertyPages(
        vnormal, mesh.VerticesSize(), 2, [&](size_t first, std::span<Normal> page) {
            for (size_t i = 0; i < page.size(); ++i) {
                const Vertex v(first + i);
                if (!mesh.IsDeleted(v)) {
                    const auto n = VertexNormalIfFaceNormalsValid(mesh, v, fnormal);
                    if (page[i][0] != n[0] || page[i][1] != n[1] || page[i][2] != n[2]) {
                        page[i] = n;
                    }
                }
            }
        });
}

/**
 * @brief Updates the stored normals of all faces.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void FaceNormals(Mesh& mesh) {
    auto fnormal = mesh.EnsureFaceProperty<Normal>("f:normal");
    /*
     * Finish all writes before any vertex can consume its incident normal.
     * Deleted slots keep their original value for version restoration.
     */
    Detail::EditPropertyPages(
        fnormal, mesh.FacesSize(), 4, [&](size_t first, std::span<Normal> page) {
            for (size_t i = 0; i < page.size(); ++i) {
                const Face face(first + i);
                if (!mesh.IsDeleted(face)) {
                    const auto n = FaceNormal(mesh, face);
                    if (page[i][0] != n[0] || page[i][1] != n[1] || page[i][2] != n[2]) {
                        page[i] = n;
                    }
                }
            }
        });
}

}
