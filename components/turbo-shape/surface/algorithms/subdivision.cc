/**
 * @file subdivision.cc
 * @brief Subdivision for halfedge mesh.
 */

#include "subdivision.h"

#include "misc.h"
#include "subdivision-charts.h"

namespace XOS::TS::Surface {

/**
 * @brief Refines polygon faces using Catmull-Clark vertex and edge stencils.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param boundaryHandling Boundary handling.
 */
void CatmullClarkSubdivision(Mesh& mesh, BoundaryHandling boundaryHandling) {
    Detail::SubdivisionCharts charts(mesh);
    auto                      positions     = mesh.EnsureVertexProperty<Point>("v:point");
    auto                      vertexFeature = mesh.GetVertexProperty<bool>("v:feature");
    auto                      edgeFeature   = mesh.GetEdgeProperty<bool>("e:feature");

    /*
     * Reserve memory.
     */
    size_t nv = mesh.VerticesCount();
    size_t ne = mesh.EdgesCount();
    size_t nf = mesh.FacesCount();
    mesh.reserve(nv + ne + nf, 2 * ne + 4 * nf, 4 * nf);

    /*
     * Get properties.
     */
    auto vpoint = mesh.AddVertexProperty<Point>("catmull:vpoint");
    auto epoint = mesh.AddEdgeProperty<Point>("catmull:epoint");
    auto fpoint = mesh.AddFaceProperty<Point>("catmull:fpoint");

    /*
     * Compute face vertices.
     */
    for (auto f : mesh.Faces()) {
        fpoint.Set(f, Centroid(mesh, f));
    }

    /*
     * Compute edge vertices.
     */
    for (auto e : mesh.Edges()) {
        /*
         * Boundary or feature edge?
         */
        if (mesh.IsBoundary(e) || (edgeFeature && edgeFeature[e])) {
            /*
             * Epoint[e] = 0.5f * (points_[mesh.GetVertex(e, 0)] +.
             */
            epoint.Set(
                e, 0.5f * (positions[mesh.GetVertex(e, 0)] + positions[mesh.GetVertex(e, 1)]));
        }

        /*
         * Interior edge.
         */
        else {
            Point p(0, 0, 0);
            p += positions[mesh.GetVertex(e, 0)];
            p += positions[mesh.GetVertex(e, 1)];
            p += fpoint[mesh.GetFace(e, 0)];
            p += fpoint[mesh.GetFace(e, 1)];
            p *= 0.25f;

            epoint.Set(e, p);
        }
    }

    /*
     * Compute new positions for old vertices.
     */
    for (auto v : mesh.Vertices()) {
        /*
         * Isolated vertex?
         */
        if (mesh.IsIsolated(v)) {
            vpoint.Set(v, positions[v]);
        }

        /*
         * Boundary vertex?
         */
        else if (mesh.IsBoundary(v)) {
            if (boundaryHandling == BoundaryHandling::PRESERVE) {
                vpoint.Set(v, positions[v]);
            } else {
                auto h1 = mesh.GetHalfedge(v);
                auto h0 = mesh.PrevHalfedge(h1);

                Point p = positions[v];
                p *= 6.0;
                p += positions[mesh.ToVertex(h1)];
                p += positions[mesh.FromVertex(h0)];
                p *= 0.125;

                vpoint.Set(v, p);
            }
        }

        /*
         * Interior feature vertex?
         */
        else if (vertexFeature && vertexFeature[v]) {
            Point p = positions[v];
            p *= 6.0;
            int count(0);

            for (auto h : mesh.Halfedges(v)) {
                if (edgeFeature[mesh.GetEdge(h)]) {
                    p += positions[mesh.ToVertex(h)];
                    ++count;
                }
            }

            if (count == 2) {
                p *= 0.125;

                vpoint.Set(v, p);
            } else {
                vpoint.Set(v, positions[v]);
            }
        }

        /*
         * Interior vertex.
         */
        else {
            /*
             * Weights from SIGGRAPH paper "Subdivision Surfaces in Character Animation".
             */
            const Scalar k = mesh.Valence(v);
            Point        p(0, 0, 0);

            for (auto vv : mesh.Vertices(v)) {
                p += positions[vv];
            }

            for (auto f : mesh.Faces(v)) {
                p += fpoint[f];
            }

            p /= (k * k);

            p += ((k - 2.0f) / k) * positions[v];

            vpoint.Set(v, p);
        }
    }

    /*
     * Assign new positions to old vertices.
     */
    for (auto v : mesh.Vertices()) {
        positions.Set(v, vpoint[v]);
    }

    /*
     * Split edges.
     */
    for (auto e : mesh.Edges()) {
        /*
         * Feature edge?
         */
        if (edgeFeature && edgeFeature[e]) {
            auto h = mesh.InsertVertex(e, epoint[e]);
            charts.Split(mesh, e, h);
            auto v  = mesh.ToVertex(h);
            auto e0 = mesh.GetEdge(h);
            auto e1 = mesh.GetEdge(mesh.NextHalfedge(h));

            vertexFeature.Set(v, true);

            edgeFeature.Set(e0, true);

            edgeFeature.Set(e1, true);
        }

        /*
         * Normal edge.
         */
        else {
            charts.Split(mesh, e, mesh.InsertVertex(e, epoint[e]));
        }
    }

    /*
     * Split faces.
     */
    for (auto f : mesh.Faces()) {
        charts.BeginFace(mesh, f);
        auto h0 = mesh.GetHalfedge(f);
        mesh.InsertEdge(h0, mesh.NextHalfedge(mesh.NextHalfedge(h0)));

        auto       h1     = mesh.NextHalfedge(h0);
        const auto center = mesh.ToVertex(mesh.InsertVertex(mesh.GetEdge(h1), fpoint[f]));

        auto h = mesh.NextHalfedge(mesh.NextHalfedge(mesh.NextHalfedge(h1)));
        while (h != h0) {
            mesh.InsertEdge(h1, h);
            h = mesh.NextHalfedge(mesh.NextHalfedge(mesh.NextHalfedge(h1)));
        }
        charts.FinishFace(mesh, center);
    }

    /*
     * Clean-up properties.
     */
    mesh.RemoveVertexProperty(vpoint);
    mesh.RemoveEdgeProperty(epoint);
    mesh.RemoveFaceProperty(fpoint);
}

/**
 * @brief Splits polygon faces without smoothing their original vertices.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void LinearSubdivision(Mesh& mesh) {
    Detail::SubdivisionCharts charts(mesh);
    auto                      positions = mesh.EnsureVertexProperty<Point>("v:point");

    /*
     * Linear subdivision of edges.
     */
    for (auto e : mesh.Edges()) {
        const auto inserted = mesh.InsertVertex(
            e, 0.5f * (positions[mesh.GetVertex(e, 0)] + positions[mesh.GetVertex(e, 1)]));
        charts.Split(mesh, e, inserted);
    }

    /*
     * Subdivide faces.
     */
    for (auto f : mesh.Faces()) {
        size_t fVal = mesh.Valence(f) / 2;

        if (fVal == 3) {
            Halfedge h0 = mesh.GetHalfedge(f);
            Halfedge h1 = mesh.NextHalfedge(mesh.NextHalfedge(h0));
            mesh.InsertEdge(h0, h1);

            h0 = mesh.NextHalfedge(h0);
            h1 = mesh.NextHalfedge(mesh.NextHalfedge(h0));
            mesh.InsertEdge(h0, h1);

            h0 = mesh.NextHalfedge(h0);
            h1 = mesh.NextHalfedge(mesh.NextHalfedge(h0));
            mesh.InsertEdge(h0, h1);
        } else {
            charts.BeginFace(mesh, f);
            Halfedge h0 = mesh.GetHalfedge(f);
            Halfedge h1 = mesh.NextHalfedge(mesh.NextHalfedge(h0));

            /*
             * NOTE: It's important to calculate the centroid before inserting the new edge.
             */
            auto cen          = Centroid(mesh, f);
            h1                = mesh.InsertEdge(h0, h1);
            const auto center = mesh.ToVertex(mesh.InsertVertex(mesh.GetEdge(h1), cen));

            auto h = mesh.NextHalfedge(mesh.NextHalfedge(mesh.NextHalfedge(h1)));
            while (h != h0) {
                mesh.InsertEdge(h1, h);
                h = mesh.NextHalfedge(mesh.NextHalfedge(mesh.NextHalfedge(h1)));
            }
            charts.FinishFace(mesh, center);
        }
    }
}

}
