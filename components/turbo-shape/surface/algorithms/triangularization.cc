/**
 * @file triangularization.cc
 * @brief Triangularization for halfedge mesh.
 */

#include "triangularization.h"

namespace XOS::TS::Surface {

namespace {

/**
 * @brief Triangulation for halfedge connectivity.
 */
class Triangulation {
public:

    /**
     * @brief Initializes the triangulation from the supplied parameters.
     * @param mesh Surface mesh whose connectivity and properties participate in the operation.
     */
    explicit Triangulation(Mesh& mesh);

    /**
     * @brief Decomposes the supplied polygons into triangles.
     * @param f Face handle in the active mesh.
     */
    void Triangulate(Face f);

private:

    /**
     * @brief Compute the weight of the triangle (i,j,k).
     * @param i Zero-based element index.
     * @param j Second element index.
     * @param k Component index.
     * @return Weight.
     */
    Scalar ComputeWeight(int i, int j, int k) const;

    /**
     * @brief Does edge (a,b) exist?
     * @param a Vertex used by the operation.
     * @param b Vertex used by the operation.
     * @return True when the triangulation is edge.
     */
    bool IsEdge(Vertex a, Vertex b) const;

    /**
     * @brief Inserts the edge.
     * @param i Zero-based element index.
     * @param j Second element index.
     * @return True if the requested operation succeeds.
     */
    bool InsertEdge(int i, int j);

    /**
     * @brief Mesh and properties.
     */
    Mesh& mesh_;

    /**
     * @brief Point coordinates in model space.
     */
    VertexProperty<Point> points_;

    /**
     * @brief Halfedges in storage order.
     */
    std::vector<Halfedge> halfedges_;

    /**
     * @brief Vertex data in storage order.
     */
    std::vector<Vertex> vertices_;

    /**
     * @brief Data for computing optimal triangulation.
     */
    std::vector<std::vector<Scalar>> weight_;

    /**
     * @brief Zero-based element index.
     */
    std::vector<std::vector<int>> index_;
};

/**
 * @brief Initializes the triangulation from the supplied parameters.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
Triangulation::Triangulation(Mesh& mesh) : mesh_(mesh) {
    points_ = mesh_.EnsureVertexProperty<Point>("v:point");
}

/**
 * @brief Decomposes the supplied polygons into triangles.
 * @param f Face handle in the active mesh.
 */
void Triangulation::Triangulate(Face f) {
    /*
     * Collect polygon halfedges.
     */
    Halfedge h0 = mesh_.GetHalfedge(f);
    halfedges_.clear();
    vertices_.clear();
    Halfedge h = h0;
    do {
        halfedges_.emplace_back(h);
        vertices_.emplace_back(mesh_.ToVertex(h));
    } while ((h = mesh_.NextHalfedge(h)) != h0);

    /*
     * Do we have at least four vertices?
     */
    const auto n = halfedges_.size();
    if (n <= 3) {
        return;
    }

    /*
     * Compute minimal triangulation by dynamic programming.
     */
    weight_.clear();
    weight_.resize(n, std::vector<Scalar>(n, std::numeric_limits<Scalar>::max()));
    index_.clear();
    index_.resize(n, std::vector<int>(n, 0));

    /*
     * Initialize 2-gons.
     */
    for (size_t i = 0; i < n - 1; ++i) {
        weight_[i][i + 1] = 0.0;
        index_[i][i + 1]  = -1;
    }

    /*
     * N-gons with n>2.
     */
    for (size_t j = 2; j < n; ++j) {
        /*
         * For all n-gons [i,i+j].
         */
        for (size_t i = 0; i < n - j; ++i) {
            auto k    = i + j;
            auto wmin = std::numeric_limits<Scalar>::max();
            auto imin = -1;

            /*
             * Find best split i < m < i+j.
             */
            for (size_t m = i + 1; m < k; ++m) {
                Scalar w = weight_[i][m] + ComputeWeight(i, m, k) + weight_[m][k];

                if (w < wmin) {
                    wmin = w;
                    imin = m;
                }
            }

            weight_[i][k] = wmin;
            index_[i][k]  = imin;
        }
    }

    /*
     * Now add triangles to mesh.
     */
    std::vector<ivec2> todo;
    todo.reserve(n);
    todo.emplace_back(0, n - 1);
    while (!todo.empty()) {
        ivec2 tri = todo.back();
        todo.pop_back();
        int start = tri[0];
        int end   = tri[1];
        if (end - start < 2) {
            continue;
        }
        int split = index_[start][end];

        InsertEdge(start, split);
        InsertEdge(split, end);

        todo.emplace_back(start, split);
        todo.emplace_back(split, end);
    }

    weight_.clear();
    index_.clear();
    halfedges_.clear();
    vertices_.clear();
}

/**
 * @brief Computes the weight.
 * @param i Zero-based element index.
 * @param j Second element index.
 * @param k Component index.
 * @return Weight.
 */
Scalar Triangulation::ComputeWeight(int i, int j, int k) const {
    const Vertex a = vertices_[i];
    const Vertex b = vertices_[j];
    const Vertex c = vertices_[k];

    /*
     * Invalid triangulation. This happens for suzanne.obj. Prevent this by giving infinite weight.
     */
    if (IsEdge(a, b) && IsEdge(b, c) && IsEdge(c, a)) {
        return std::numeric_limits<Scalar>::max();
    }

    const Point& pa = points_[a];
    const Point& pb = points_[b];
    const Point& pc = points_[c];

    return Sqrnorm(Cross(pb - pa, pc - pa));
}

/**
 * @brief Tests whether the current element is a edge.
 * @param a Vertex used by the operation.
 * @param b Vertex used by the operation.
 * @return True when the triangulation is edge.
 */
bool Triangulation::IsEdge(Vertex a, Vertex b) const {
    return mesh_.FindHalfedge(a, b).IsValid();
}

/**
 * @brief Inserts the edge.
 * @param i Zero-based element index.
 * @param j Second element index.
 * @return True if the requested operation succeeds.
 */
bool Triangulation::InsertEdge(int i, int j) {
    Halfedge h0 = halfedges_[i];
    Halfedge h1 = halfedges_[j];
    Vertex   v0 = vertices_[i];
    Vertex   v1 = vertices_[j];

    /*
     * Does edge already exist?
     */
    if (mesh_.FindHalfedge(v0, v1).IsValid()) {
        return false;
    }

    /*
     * Can we reach v1 from h0?
     */
    {
        Halfedge h = h0;
        do {
            h = mesh_.NextHalfedge(h);
            if (mesh_.ToVertex(h) == v1) {
                mesh_.InsertEdge(h0, h);
                return true;
            }
        } while (h != h0);
    }

    /*
     * Can we reach v0 from h1?
     */
    {
        Halfedge h = h1;
        do {
            h = mesh_.NextHalfedge(h);
            if (mesh_.ToVertex(h) == v0) {
                mesh_.InsertEdge(h1, h);
                return true;
            }
        } while (h != h1);
    }

    return false;
}
}

/**
 * @brief Decomposes the supplied polygons into triangles.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void Triangulate(Mesh& mesh) {
    Triangulation tr(mesh);
    for (auto f : mesh.Faces()) {
        tr.Triangulate(f);
    }
}

/**
 * @brief Decomposes the supplied polygons into triangles.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param f Face handle in the active mesh.
 */
void Triangulate(Mesh& mesh, Face f) {
    Triangulation(mesh).Triangulate(f);
}

}
