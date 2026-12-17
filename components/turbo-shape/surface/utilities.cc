/**
 * @file utilities.cc
 * @brief Utilities for halfedge mesh.
 */

#include "utilities.h"

#include "algorithms/normals.h"
#include "base/parallel/parallel.h"

namespace XOS::TS::Surface {

/**
 * @brief Computes the axis-aligned extent of the supplied positions.
 * @param mesh Read-only surface mesh.
 * @return Bounds.
 */
XOS::TS::Math3D::AABB::Box Bounds(const Mesh& mesh) {
    /*
     * Scan each contiguous page once. Fold bounds in slot order so tied extrema
     * keep their original sign even when pages are processed concurrently.
     */
    using Box              = XOS::TS::Math3D::AABB::Box;
    const auto       slots = mesh.VerticesSize();
    const bool       dense = slots == mesh.VerticesCount();
    const size_t     count = (slots + kSegmentCellSize - 1) / kSegmentCellSize;
    std::vector<Box> ranges(count);
    Base::ParallelFor(count, 24, [&](size_t page) {
        const auto   first  = page * kSegmentCellSize;
        const auto   size   = std::min(slots - first, kSegmentCellSize);
        const Point* points = &mesh.GetPosition(Vertex(first));
        auto&        low    = ranges[page].RefMin();
        auto&        high   = ranges[page].RefMax();
        for (size_t i = 0; i < size; ++i) {
            if (dense || !mesh.IsDeleted(Vertex(first + i))) {
                const auto p = ToGLM(points[i]);
                low          = glm::min(low, p);
                high         = glm::max(high, p);
            }
        }
    });
    Box   box;
    auto& low  = box.RefMin();
    auto& high = box.RefMax();
    for (const auto& range : ranges) {
        low  = glm::min(low, range.GetMin());
        high = glm::max(high, range.GetMax());
    }
    return box;
}

/**
 * @brief Averages the positions of the selected vertices.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @return Vertices position average.
 */
Point VerticesPositionAverage(Mesh& mesh) {
    Point p(0, 0, 0);

    size_t count = 0;

    for (auto v : mesh.Vertices()) {
        /*
         * And adding the position of the current vertex to the average point.
         */
        p = (float)count / (float)(count + 1) * p + mesh.GetPosition(v) / (float)(count + 1);

        count++;
    }

    return p;
}

/**
 * @brief Finds the greatest distance from the reference point to the selected vertices.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param point Point in model coordinates.
 * @return Vertices max distance.
 */
Scalar VerticesMaxDistance(Mesh& mesh, const Point& point) {
    Scalar distance = 0;
    auto   p0       = ToGLM(point);

    for (auto v : mesh.Vertices()) {
        /*
         * Compute the distance between the point and the vertex.
         */
        auto d = glm::distance(ToGLM(mesh.GetPosition(v)), p0);

        if (d > distance) {
            distance = d;
        }
    }

    return distance;
}

/**
 * @brief Flips the faces.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh> FlipFaces(Mesh& mesh) {
    auto newMesh = std::make_shared<Mesh>();

    for (auto v : mesh.Vertices()) {
        newMesh->AddVertex(mesh.GetPosition(v));
    }

    std::vector<Vertex> vertices;

    for (auto f : mesh.Faces()) {
        /*
         * Clear.
         */
        vertices.clear();

        for (auto v : mesh.Vertices(f)) {
            vertices.push_back(v);
        }

        /*
         * Reverse the order of the vertices.
         */
        std::reverse(vertices.begin(), vertices.end());

        newMesh->AddFace(vertices);
    }

    return newMesh;
}

/**
 * @brief Finds the smallest polygon area in the mesh.
 * @param mesh Read-only surface mesh.
 * @return Min face area.
 */
Scalar MinFaceArea(const Mesh& mesh) {
    static auto faceArea = [](const Mesh& mesh, Face f) {
        Point a(0, 0, 0), q, r;

        for (auto h : mesh.Halfedges(f)) {
            q = mesh.GetPosition(mesh.FromVertex(h));
            r = mesh.GetPosition(mesh.ToVertex(h));

            a += Cross(q, r);
        }

        return 0.5f * Norm(a);
    };

    auto minArea = std::numeric_limits<Scalar>::max();

    for (auto f : mesh.Faces()) {
        auto area = faceArea(mesh, f);

        /*
         * Update the minimum face area.
         */
        minArea = std::min(area, minArea);
    }

    return minArea;
}

/**
 * @brief Measures the distance between the two edge endpoints.
 * @param mesh Read-only surface mesh.
 * @param e Edge handle in the active mesh.
 * @return Length of the selected edge in model units.
 */
Scalar EdgeLength(const Mesh& mesh, Edge e) {
    return Distance(mesh.GetPosition(mesh.GetVertex(e, 0)), mesh.GetPosition(mesh.GetVertex(e, 1)));
}

/**
 * @brief Measures the distance between the two edge endpoints.
 * @param mesh Read-only surface mesh.
 * @param h Halfedge handle in the active mesh.
 * @return Length of the selected edge in model units.
 */
Scalar EdgeLength(const Mesh& mesh, Halfedge h) {
    return EdgeLength(mesh, mesh.GetEdge(h));
}

/**
 * @brief Computes the arithmetic mean of the mesh edge lengths.
 * @param mesh Read-only surface mesh.
 * @return Mean edge length.
 */
Scalar MeanEdgeLength(const Mesh& mesh) {
    Scalar length = 0;

    size_t count = 0;

    for (auto e : mesh.Edges()) {
        auto l = EdgeLength(mesh, e);

        length = (float)count / (float)(count + 1) * length + l / (float)(count + 1);

        count++;
    }

    return length;
}

/**
 * @brief Computes the center of the face vertices.
 * @param mesh Read-only surface mesh.
 * @param f Face handle in the active mesh.
 * @return Face center.
 */
Point FaceCenter(const Mesh& mesh, const Face f) {
    if (!mesh.IsValid(f) || mesh.IsDeleted(f)) {
        return Point();
    }

    Point  p(0, 0, 0);
    size_t count = 0;
    for (const auto& v : mesh.Vertices(f)) {
        assert(mesh.IsValid(v) && !mesh.IsDeleted(v));
        p += mesh.GetPosition(v);
        count++;
    }
    p /= (float)count;

    return p;
}

/**
 * @brief Computes the midpoint of the edge endpoints.
 * @param mesh Read-only surface mesh.
 * @param h Halfedge handle in the active mesh.
 * @return Edge center.
 */
Point EdgeCenter(const Mesh& mesh, const Halfedge h) {
    if (!mesh.IsValid(h) || mesh.IsDeleted(h)) {
        return Point();
    }
    auto p0 = mesh.GetPosition(mesh.FromVertex(h));
    auto p1 = mesh.GetPosition(mesh.ToVertex(h));
    return (p0 + p1) * 0.5f;
}

/**
 * @brief Computes the midpoint of the edge endpoints.
 * @param mesh Read-only surface mesh.
 * @param e Edge handle in the active mesh.
 * @return Edge center.
 */
Point EdgeCenter(const Mesh& mesh, const Edge e) {
    return EdgeCenter(mesh, mesh.GetHalfedge(e, 0));
}

/**
 * @brief Tests whether the supplied geometric domains intersect.
 * @param mesh Read-only surface mesh.
 * @param face Face to process.
 * @param line Line in model coordinates.
 * @return True if the requested operation succeeds.
 */
bool DoIntersect(const Mesh& mesh, Face face, const XOS::TS::Math3D::LineOriented& line) {
    if (!mesh.IsValid(face) || mesh.IsDeleted(face)) {
        return false;
    }
    XOS::TS::Math3D::Sign         faceSign = XOS::TS::Math3D::Sign::ZERO;
    XOS::TS::Math3D::LineOriented l0;
    for (auto h : mesh.Halfedges(face)) {
        auto s = mesh.FromVertex(h);
        auto t = mesh.ToVertex(h);
        l0.Set(ToGLM(mesh.GetPosition(t)), ToGLM(mesh.GetPosition(s)));
        auto side = XOS::TS::Math3D::LineOriented::Side(line, l0);
        if (side != XOS::TS::Math3D::Sign::ZERO) {
            if (faceSign != XOS::TS::Math3D::Sign::ZERO && side != faceSign) {
                return false;
            }
            faceSign = side;
        }
    }

    return true;
}

/**
 * @brief Fits a supporting plane to the supplied vertices.
 * @param mesh Read-only surface mesh.
 * @param face Face to process.
 * @return Approximate plane.
 * @throws std::invalid_argument Face is invalidate.
 */
XOS::TS::Math3D::Plane ApproximatePlane(const Mesh& mesh, Face face) {
    if (!mesh.IsValid(face) || mesh.IsDeleted(face)) {
        throw std::invalid_argument("face is invalidate");
    }

    glm::vec3 center        = {0, 0, 0};
    int       verticesCount = 0;
    for (const auto& v : mesh.Vertices(face)) {
        assert(mesh.IsValid(v) && !mesh.IsDeleted(v));
        center += ToGLM(mesh.GetPosition(v));
        verticesCount++;
    }
    center /= (float)verticesCount;

    glm::vec3 normal = ToGLM(FaceNormal(mesh, face));

    return XOS::TS::Math3D::Plane(normal, center);
}

/**
 * @brief Computes the faces vertices result for halfedge connectivity.
 * @param mesh Read-only surface mesh.
 * @param faces Faces participating in the operation.
 * @param count Number of entries to process.
 * @return Faces vertices.
 */
std::vector<Vertex> FacesVertices(const Mesh& mesh, const Face* faces, size_t count) {
    if (nullptr == faces || 0 == count) {
        return {};
    }

    std::vector<Vertex> vertices;
    std::vector<bool>   bitMask;
    bitMask.resize(mesh.VerticesSize(), false);
    for (decltype(count) i = 0; i < count; ++i) {
        auto face = faces[i];
        if (!mesh.IsValid(face) || !mesh.IsDeleted(face)) {
            continue;
        }

        for (const auto& v : mesh.Vertices(face)) {
            if (bitMask[v.Index()]) {
                continue;
            }
            bitMask[v.Index()] = true;
            vertices.emplace_back(v);
        }
    }

    return vertices;
}

/**
 * @brief Computes the edges vertices result for halfedge connectivity.
 * @param mesh Read-only surface mesh.
 * @param edges Edges participating in the operation.
 * @param count Number of entries to process.
 * @return Edges vertices.
 */
std::vector<Vertex> EdgesVertices(const Mesh& mesh, const Edge* edges, size_t count) {
    if (nullptr == edges || 0 == count) {
        return {};
    }

    std::vector<Vertex> vertices;
    std::vector<bool>   bitMask;
    bitMask.resize(mesh.VerticesSize(), false);
    for (decltype(count) i = 0; i < count; ++i) {
        auto edge = edges[i];
        if (!mesh.IsValid(edge) || !mesh.IsDeleted(edge)) {
            continue;
        }

        auto h = mesh.GetHalfedge(edge, 0);

        auto v0 = mesh.ToVertex(h);
        if (!bitMask[v0.Index()]) {
            bitMask[v0.Index()] = true;
            vertices.emplace_back(v0);
        }

        auto v1 = mesh.FromVertex(h);
        if (!bitMask[v1.Index()]) {
            bitMask[v1.Index()] = true;
            vertices.emplace_back(v1);
        }
    }

    return vertices;
}

}
