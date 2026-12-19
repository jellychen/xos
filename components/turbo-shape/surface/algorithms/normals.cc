/**
 * @file normals.cc
 * @brief Normals for halfedge mesh.
 */

#include "normals.h"

#include "surface/property-pages.h"

#include <cmath>

namespace XOS::TS::Surface {

/**
 * @brief Computes an area vector about a local origin to avoid translation cancellation.
 * @param mesh Inspected mesh with simple rings.
 * @param face Live polygon.
 * @return Unit normal or zero for a singular area vector.
 */
Normal LocalFaceNormal(const Mesh& mesh, Face face) {
    const auto point = [&](Vertex v) {
        const auto& p = mesh.GetPosition(v);
        return glm::dvec3(p[0], p[1], p[2]);
    };
    auto       h      = mesh.GetHalfedge(face);
    const auto first  = h;
    const auto origin = point(mesh.ToVertex(h));
    glm::dvec3 area(0);
    h             = mesh.NextHalfedge(h);
    auto previous = point(mesh.ToVertex(h)) - origin;
    for (h = mesh.NextHalfedge(h); h != first; h = mesh.NextHalfedge(h)) {
        const auto current = point(mesh.ToVertex(h)) - origin;
        area += glm::cross(previous, current);
        previous = current;
    }
    const auto length = std::hypot(area.x, area.y, area.z);
    if (!(length > 0) || !std::isfinite(length)) {
        return Normal(0);
    }
    area /= length;
    return Normal(area.x, area.y, area.z);
}

/**
 * @brief Updates authored normal caches using translation-stable polygon areas.
 * @param mesh Fully inspected working version with validated property types.
 * @return False for an unusable area vector.
 */
bool RefreshNormalCaches(Mesh& mesh) {
    const bool vertices = mesh.HasVertexProperty("v:normal");
    if (vertices || mesh.HasFaceProperty("f:normal")) {
        auto normals = mesh.EnsureFaceProperty<Normal>("f:normal");
        for (auto f : mesh.Faces()) {
            const auto n = LocalFaceNormal(mesh, f);
            if (!(Dot(n, n) > 0)) {
                return false;
            }
            normals.Set(f, n);
        }
        if (vertices) {
            VertexNormalsIfFaceNormalsValid(mesh);
        }
    }
    return true;
}

/**
 * @brief Recomputes existing normal columns without filtering geometric defects.
 * @param mesh Editable mesh with complete face rings and vertex fans.
 * @return False for incompatible property types. Zero-area faces receive a zero vector.
 */
bool RefreshEditNormals(Mesh& mesh) {
    const bool vertices = mesh.HasVertexProperty("v:normal");
    const bool faces    = mesh.HasFaceProperty("f:normal");
    if (!vertices && !faces) {
        return true;
    }
    if ((vertices && !mesh.GetVertexProperty<Normal>("v:normal")) ||
        (faces && !mesh.GetFaceProperty<Normal>("f:normal"))) {
        return false;
    }
    const auto normals = mesh.EnsureFaceProperty<Normal>("f:normal");
    Detail::EditPropertyPages(
        normals, mesh.FacesSize(), 4, [&](size_t first, std::span<Normal> page) {
            for (size_t i = 0; i < page.size(); ++i) {
                const Face face(first + i);
                if (!mesh.IsDeleted(face)) {
                    page[i] = LocalFaceNormal(mesh, face);
                }
            }
        });
    if (vertices) {
        VertexNormalsIfFaceNormalsValid(mesh);
    }
    return true;
}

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
    return VertexNormalWithCache(mesh, v, {});
}

/**
 * @brief Reuses polygon normals while preserving local triangle cross products.
 * @param mesh Read-only surface mesh.
 * @param v Vertex handle in the active mesh.
 * @param polygons Optional face-slot normals for all live nontriangles.
 * @return Angle-weighted unit normal, or zero on an isolated vertex.
 */
Normal VertexNormalWithCache(const Mesh& mesh, Vertex v, std::span<const Normal> polygons) {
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
                    if (isTriangle) {
                        n = Normalize(Cross(p1, p2));
                    } else {
                        const auto f = mesh.GetFace(h);
                        n = f.Index() < polygons.size() ? polygons[f.Index()] : FaceNormal(mesh, f);
                    }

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
