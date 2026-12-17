/**
 * @file misc.cc
 * @brief Misc for halfedge mesh.
 */

#include "misc.h"

namespace XOS::TS::Surface {

/**
 * @brief Retrieves the triangle area.
 * @param p0 Point in model coordinates.
 * @param p1 Point in model coordinates.
 * @param p2 Point in model coordinates.
 * @return Triangle area.
 */
Scalar GetTriangleArea(const Point& p0, const Point& p1, const Point& p2) {
    return Scalar(0.5) * Norm(Cross(p1 - p0, p2 - p0));
}

/**
 * @brief Measures the area enclosed by the polygon boundary.
 * @param mesh Read-only surface mesh.
 * @param f Face handle in the active mesh.
 * @return Area in square model units.
 */
Scalar FaceArea(const Mesh& mesh, Face f) {
    Point a(0, 0, 0), q, r;
    for (auto h : mesh.Halfedges(f)) {
        q = mesh.GetPosition(mesh.FromVertex(h));
        r = mesh.GetPosition(mesh.ToVertex(h));
        a += Cross(q, r);
    }

    return 0.5 * Norm(a);
}

/**
 * @brief Measures total surface area in square model units.
 * @param mesh Read-only surface mesh.
 * @return Surface area.
 */
Scalar SurfaceArea(const Mesh& mesh) {
    Scalar A(0);
    for (auto f : mesh.Faces()) {
        A += FaceArea(mesh, f);
    }

    return A;
}

/**
 * @brief Measures the surface area associated with the specified edge.
 * @param mesh Read-only surface mesh.
 * @param e Edge handle in the active mesh.
 * @return Edge area.
 */
Scalar EdgeArea(const Mesh& mesh, Edge e) {
    Scalar A(0.0);
    Face   f0 = mesh.GetFace(e, 0);
    Face   f1 = mesh.GetFace(e, 1);
    if (f0.IsValid()) {
        A += FaceArea(mesh, f0) / mesh.Valence(f0);
    }
    if (f1.IsValid()) {
        A += FaceArea(mesh, f1) / mesh.Valence(f1);
    }

    return A;
}

/**
 * @brief Computes the voronoi area result for halfedge connectivity.
 * @param mesh Read-only surface mesh.
 * @param v Vertex handle in the active mesh.
 * @return Voronoi area.
 */
Scalar VoronoiArea(const Mesh& mesh, Vertex v) {
    Scalar A(0.0);
    for (auto f : mesh.Faces(v)) {
        A += FaceArea(mesh, f) / mesh.Valence(f);
    }

    return A;
}

/**
 * @brief Computes the voronoi area mixed result for halfedge connectivity.
 * @param mesh Read-only surface mesh.
 * @param v Vertex handle in the active mesh.
 * @return Voronoi area mixed.
 */
Scalar VoronoiAreaMixed(const Mesh& mesh, Vertex v) {
    Scalar area(0.0);

    if (!mesh.IsIsolated(v)) {
        Halfedge h0, h1, h2;
        dvec3    p, q, r, pq, qr, pr;
        double   dotp, dotq, dotr;
        double   cotq, cotr;

        for (auto h : mesh.Halfedges(v)) {
            h0 = h;
            h1 = mesh.NextHalfedge(h0);
            h2 = mesh.NextHalfedge(h1);

            if (mesh.IsBoundary(h0)) {
                continue;
            }

            /*
             * Three vertex positions.
             */
            p = (dvec3)mesh.GetPosition(mesh.ToVertex(h2));
            q = (dvec3)mesh.GetPosition(mesh.ToVertex(h0));
            r = (dvec3)mesh.GetPosition(mesh.ToVertex(h1));

            /*
             * Edge vectors.
             */
            (pq = q) -= p;
            (qr = r) -= q;
            (pr = r) -= p;

            /*
             * Compute and check triangle area.
             */
            const auto triangleArea = Norm(Cross(pq, pr));
            if (triangleArea <= std::numeric_limits<double>::min()) {
                continue;
            }

            /*
             * Dot products for each corner (of its two emanating edge vectors).
             */
            dotp = Dot(pq, pr);
            dotq = -Dot(qr, pq);
            dotr = Dot(qr, pr);

            /*
             * Angle at p is obtuse.
             */
            if (dotp < 0.0) {
                area += 0.25 * triangleArea;
            }

            /*
             * Angle at q or r obtuse.
             */
            else if (dotq < 0.0 || dotr < 0.0) {
                area += 0.125 * triangleArea;
            }

            /*
             * No obtuse angles.
             */
            else {
                /*
                 * Cot(angle) = cos(angle)/sin(angle) = Dot(A,B)/Norm(Cross(A,B)).
                 */
                cotq = dotq / triangleArea;
                cotr = dotr / triangleArea;

                /*
                 * Clamp cot(angle) by clamping angle to [3, 177].
                 */
                area += 0.125 * (Sqrnorm(pr) * ClampCot(cotq) + Sqrnorm(pq) * ClampCot(cotr));
            }
        }
    }

    assert(!std::isnan(area));
    assert(!std::isinf(area));

    return area;
}

/**
 * @brief Measures the volume enclosed by an oriented surface.
 * @param mesh Read-only surface mesh.
 * @return Signed volume in cubic model units.
 * @throws InvalidInputException Input is not a triangle mesh.
 */
Scalar Volume(const Mesh& mesh) {
    if (!mesh.IsTriangleMesh()) {
        throw InvalidInputException("Input is not a triangle mesh!");
    }

    Scalar volume(0);
    for (const auto f : mesh.Faces()) {
        auto        fv = mesh.Vertices(f);
        const auto& p0 = mesh.GetPosition(*fv);
        const auto& p1 = mesh.GetPosition(*(++fv));
        const auto& p2 = mesh.GetPosition(*(++fv));

        volume += Scalar(1.0) / Scalar(6.0) * Dot(Cross(p0, p1), p2);
    }

    return std::abs(volume);
}

/**
 * @brief Computes the arithmetic center of the supplied positions.
 * @param mesh Read-only surface mesh.
 * @param f Face handle in the active mesh.
 * @return Arithmetic mean of the positions.
 */
Point Centroid(const Mesh& mesh, Face f) {
    Point  c(0, 0, 0);
    Scalar n(0);
    for (auto v : mesh.Vertices(f)) {
        c += mesh.GetPosition(v);
        ++n;
    }
    c /= n;
    return c;
}

/**
 * @brief Computes the arithmetic center of the supplied positions.
 * @param mesh Read-only surface mesh.
 * @return Arithmetic mean of the positions.
 */
Point Centroid(const Mesh& mesh) {
    Point  center(0, 0, 0), c;
    Scalar aa(0), a;
    for (auto f : mesh.Faces()) {
        a = FaceArea(mesh, f);
        c = Centroid(mesh, f);
        aa += a;
        center += a * c;
    }
    center /= aa;
    return center;
}

/**
 * @brief Performs the dual step for halfedge connectivity.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void Dual(Mesh& mesh) {
    /*
     * The new dualized mesh.
     */
    Mesh tmp;

    /*
     * Remember new vertices per face.
     */
    auto fvertex = mesh.AddFaceProperty<Vertex>("f:vertex");

    /*
     * Add centroid for each face.
     */
    for (auto f : mesh.Faces()) {
        fvertex.Set(f, tmp.AddVertex(Centroid(mesh, f)));
    }

    /*
     * Add new face for each vertex.
     */
    for (auto v : mesh.Vertices()) {
        std::vector<Vertex> vertices;
        for (auto f : mesh.Faces(v)) {
            vertices.push_back(fvertex[f]);
        }

        tmp.AddFace(vertices);
    }

    /*
     * Swap old and new meshes, don't copy properties.
     */
    mesh.assign(tmp);
}

/**
 * @brief Computes the cotangent weight of an edge from its incident triangles.
 * @param mesh Read-only surface mesh.
 * @param e Edge handle in the active mesh.
 * @return Cotan weight.
 */
double CotanWeight(const Mesh& mesh, Edge e) {
    double weight = 0.0;

    const Halfedge h0 = mesh.GetHalfedge(e, 0);
    const Halfedge h1 = mesh.GetHalfedge(e, 1);

    const dvec3 p0 = (dvec3)mesh.GetPosition(mesh.ToVertex(h0));
    const dvec3 p1 = (dvec3)mesh.GetPosition(mesh.ToVertex(h1));

    if (!mesh.IsBoundary(h0)) {
        const dvec3  p2   = (dvec3)mesh.GetPosition(mesh.ToVertex(mesh.NextHalfedge(h0)));
        const dvec3  d0   = p0 - p2;
        const dvec3  d1   = p1 - p2;
        const double area = Norm(Cross(d0, d1));
        if (area > std::numeric_limits<double>::min()) {
            const double cot = Dot(d0, d1) / area;

            weight += cot;
        }
    }

    if (!mesh.IsBoundary(h1)) {
        const dvec3  p2   = (dvec3)mesh.GetPosition(mesh.ToVertex(mesh.NextHalfedge(h1)));
        const dvec3  d0   = p0 - p2;
        const dvec3  d1   = p1 - p2;
        const double area = Norm(Cross(d0, d1));
        if (area > std::numeric_limits<double>::min()) {
            const double cot = Dot(d0, d1) / area;

            weight += cot;
        }
    }

    assert(!std::isnan(weight));
    assert(!std::isinf(weight));

    return weight;
}

/**
 * @brief Computes the laplace result for halfedge connectivity.
 * @param mesh Read-only surface mesh.
 * @param v Vertex handle in the active mesh.
 * @return Laplace.
 */
Point Laplace(const Mesh& mesh, Vertex v) {
    Point laplace(0.0, 0.0, 0.0);

    if (!mesh.IsIsolated(v)) {
        Scalar sumWeights(0.0);

        for (auto h : mesh.Halfedges(v)) {
            const auto weight = CotanWeight(mesh, mesh.GetEdge(h));
            sumWeights += weight;
            laplace += weight * mesh.GetPosition(mesh.ToVertex(h));
        }

        laplace -= sumWeights * mesh.GetPosition(v);
        laplace /= Scalar(2.0) * VoronoiArea(mesh, v);
    }

    return laplace;
}

/**
 * @brief Computes the minimum distance between a point and a finite segment.
 * @param p Point in model coordinates.
 * @param v0 First vertex.
 * @param v1 Second vertex.
 * @param nearestPoint Nearest point.
 * @return Dist point line segment.
 */
Scalar DistPointLineSegment(const Point& p, const Point& v0, const Point& v1, Point& nearestPoint) {
    Point  d1(p - v0);
    Point  d2(v1 - v0);
    Point  minV(v0);
    Scalar t = Dot(d2, d2);

    if (t > std::numeric_limits<Scalar>::min()) {
        t = Dot(d1, d2) / t;
        if (t > 1.0) {
            d1 = p - (minV = v1);
        } else if (t > 0.0) {
            d1 = p - (minV = v0 + d2 * t);
        }
    }

    nearestPoint = minV;
    return Norm(d1);
}

/**
 * @brief Computes the minimum distance between a point and a triangle.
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
    Point&       nearestPoint) {
    Point v0v1 = v1 - v0;
    Point v0v2 = v2 - v0;

    /*
     * Not normalized.
     */
    Point  n = Cross(v0v1, v0v2);
    Scalar d = Sqrnorm(n);

    if (fabs(d) < std::numeric_limits<Scalar>::min()) {
        Point query;
        Point nearest;

        auto distance = DistPointLineSegment(p, v0, v1, nearest);

        auto other = DistPointLineSegment(p, v1, v2, query);
        if (other < distance) {
            distance = other;
            nearest  = query;
        }

        other = DistPointLineSegment(p, v2, v0, query);
        if (other < distance) {
            distance = other;
            nearest  = query;
        }

        nearestPoint = nearest;
        return distance;
    }

    Scalar invD = 1.0 / d;
    Point  v1v2 = v2;
    v1v2 -= v1;
    Point v0p = p;
    v0p -= v0;
    Point  t = Cross(v0p, n);
    Scalar a = Dot(t, v0v2) * -invD;
    Scalar b = Dot(t, v0v1) * invD;
    Scalar s01, s02, s12;

    if (a < 0) {
        s02 = Dot(v0v2, v0p) / Sqrnorm(v0v2);
        if (s02 < 0.0) {
            s01 = Dot(v0v1, v0p) / Sqrnorm(v0v1);
            if (s01 <= 0.0) {
                v0p = v0;
            } else if (s01 >= 1.0) {
                v0p = v1;
            } else {
                (v0p = v0) += (v0v1 *= s01);
            }
        } else if (s02 > 1.0) {
            s12 = Dot(v1v2, (p - v1)) / Sqrnorm(v1v2);
            if (s12 >= 1.0) {
                v0p = v2;
            } else if (s12 <= 0.0) {
                v0p = v1;
            } else {
                (v0p = v1) += (v1v2 *= s12);
            }
        } else {
            (v0p = v0) += (v0v2 *= s02);
        }
    } else if (b < 0.0) {
        s01 = Dot(v0v1, v0p) / Sqrnorm(v0v1);
        if (s01 < 0.0) {
            s02 = Dot(v0v2, v0p) / Sqrnorm(v0v2);
            if (s02 <= 0.0) {
                v0p = v0;
            } else if (s02 >= 1.0) {
                v0p = v2;
            } else {
                (v0p = v0) += (v0v2 *= s02);
            }
        } else if (s01 > 1.0) {
            s12 = Dot(v1v2, (p - v1)) / Sqrnorm(v1v2);
            if (s12 >= 1.0) {
                v0p = v2;
            } else if (s12 <= 0.0) {
                v0p = v1;
            } else {
                (v0p = v1) += (v1v2 *= s12);
            }
        } else {
            (v0p = v0) += (v0v1 *= s01);
        }
    } else if (a + b > 1.0) {
        s12 = Dot(v1v2, (p - v1)) / Sqrnorm(v1v2);
        if (s12 >= 1.0) {
            s02 = Dot(v0v2, v0p) / Sqrnorm(v0v2);
            if (s02 <= 0.0) {
                v0p = v0;
            } else if (s02 >= 1.0) {
                v0p = v2;
            } else {
                (v0p = v0) += (v0v2 *= s02);
            }
        } else if (s12 <= 0.0) {
            s01 = Dot(v0v1, v0p) / Sqrnorm(v0v1);
            if (s01 <= 0.0) {
                v0p = v0;
            } else if (s01 >= 1.0) {
                v0p = v1;
            } else {
                (v0p = v0) += (v0v1 *= s01);
            }
        } else {
            (v0p = v1) += (v1v2 *= s12);
        }
    } else {
        n *= (Dot(n, v0p) * invD);
        (v0p = p) -= n;
    }

    nearestPoint = v0p;
    v0p -= p;
    return Norm(v0p);
}

}
