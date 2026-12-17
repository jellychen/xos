/**
 * @file hole-filling.cc
 * @brief Hole filling for halfedge mesh.
 */

#include "hole-filling.h"

#include "fairing.h"
#include "normals.h"

namespace XOS::TS::Surface {

namespace {

/**
 * @brief Hole filling for halfedge connectivity.
 */
class HoleFilling {
public:

    /**
     * @brief Initializes the hole filling from the supplied parameters.
     * @param mesh Surface mesh whose connectivity and properties participate in the operation.
     */
    explicit HoleFilling(Mesh& mesh);

    /**
     * @brief Triangulates the selected boundary and refines the inserted patch.
     * @param h Halfedge handle in the active mesh.
     */
    void FillHole(Halfedge h);

private:

    /**
     * @brief Weight for halfedge connectivity.
     */
    struct Weight {
        /**
         * @brief Initializes the weight from the supplied parameters.
         * @param angle Rotation or opening angle in radians.
         * @param area Area.
         */
        Weight(
            Scalar angle = std::numeric_limits<Scalar>::max(),
            Scalar area  = std::numeric_limits<Scalar>::max())
            : angle_(angle), area_(area) {
        }

        /**
         * @brief Adds the operand values.
         * @param rhs Right operand of the comparison or arithmetic operation.
         * @return Value produced by the operation.
         */
        Weight operator+(const Weight& rhs) const {
            return Weight(std::max(angle_, rhs.angle_), area_ + rhs.area_);
        }

        /**
         * @brief Compares values in ascending order.
         * @param rhs Right operand of the comparison or arithmetic operation.
         * @return True if the comparison holds.
         */
        bool operator<(const Weight& rhs) const {
            return (angle_ < rhs.angle_ || (angle_ == rhs.angle_ && area_ < rhs.area_));
        }

        /**
         * @brief Angular extent in radians.
         */
        Scalar angle_;

        /**
         * @brief Area.
         */
        Scalar area_;
    };

    /**
     * @brief Compute optimal triangulation of hole throws InvalidInputException in case of a
     * non-manifold hole.
     * @param h Halfedge handle in the active mesh.
     */
    void TriangulateHole(Halfedge h);

    /**
     * @brief Compute the weight of the triangle (i,j,k).
     * @param i Zero-based element index.
     * @param j Second element index.
     * @param k Component index.
     * @return Weight.
     */
    Weight ComputeWeight(int i, int j, int k) const;

    /**
     * @brief Refine triangulation (isotropic remeshing).
     */
    void Refine();

    /**
     * @brief Splits the long edges.
     * @param lmax Lmax.
     */
    void SplitLongEdges(const Scalar lmax);

    /**
     * @brief Collapses eligible edges below the requested length threshold.
     * @param lmin Lmin.
     */
    void CollapseShortEdges(const Scalar lmin);

    /**
     * @brief Flips the edges.
     */
    void FlipEdges();

    /**
     * @brief Relaxes the current parameterization with fixed boundary constraints.
     */
    void Relax();

    /**
     * @brief Smooths the selected region under the prescribed constraints.
     */
    void Fair();

    /**
     * @brief Returns a vertex of the ordered hole boundary.
     * @param i Element index.
     * @return Hole vertex.
     */
    Vertex HoleVertex(unsigned int i) const {
        assert(i < hole_.size());
        return mesh_.ToVertex(hole_[i]);
    }

    /**
     * @brief Computes the opposite normal result for halfedge connectivity.
     * @param i Element index.
     * @return Opposite normal.
     */
    Normal OppositeNormal(unsigned int i) const {
        assert(i < hole_.size());
        return FaceNormal(mesh_, mesh_.GetFace(mesh_.OppositeHalfedge(hole_[i])));
    }

    /**
     * @brief Does interior GetEdge (_a,_b) exist already?
     * @param a Vertex used by the operation.
     * @param b Vertex used by the operation.
     * @return True when the hole filling is interior edge.
     */
    bool IsInteriorEdge(Vertex a, Vertex b) const;

    /**
     * @brief Triangle area.
     * @param a Vertex used by the operation.
     * @param b Vertex used by the operation.
     * @param c Vertex used by the operation.
     * @return Computed scalar.
     */
    Scalar ComputeArea(Vertex a, Vertex b, Vertex c) const;

    /**
     * @brief Triangle normal.
     * @param a Vertex used by the operation.
     * @param b Vertex used by the operation.
     * @param c Vertex used by the operation.
     * @return Normal.
     */
    Point ComputeNormal(Vertex a, Vertex b, Vertex c) const;

    /**
     * @brief Dihedral angle.
     * @param n1 Point used for this operation.
     * @param n2 Point used for this operation.
     * @return Angle.
     */
    Scalar ComputeAngle(const Point& n1, const Point& n2) const;

    /**
     * @brief Mesh and properties.
     */
    Mesh& mesh_;

    /**
     * @brief Point coordinates in model space.
     */
    VertexProperty<Point> points_;

    /**
     * @brief Flag controlling vlocked.
     */
    VertexProperty<bool> vlocked_;

    /**
     * @brief Flag controlling elocked.
     */
    EdgeProperty<bool> elocked_;

    /**
     * @brief Hole in storage order.
     */
    std::vector<Halfedge> hole_;

    /**
     * @brief Data for computing optimal triangulation.
     */
    std::vector<std::vector<Weight>> weight_;

    /**
     * @brief Zero-based element index.
     */
    std::vector<std::vector<int>> index_;
};

/**
 * @brief Initializes the hole filling from the supplied parameters.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
HoleFilling::HoleFilling(Mesh& mesh) : mesh_(mesh) {
    points_ = mesh_.EnsureVertexProperty<Point>("v:point");
}

/**
 * @brief Tests whether the hole filling is interior edge.
 * @param a Vertex used by the operation.
 * @param b Vertex used by the operation.
 * @return True when the hole filling is interior edge.
 */
bool HoleFilling::IsInteriorEdge(Vertex a, Vertex b) const {
    Halfedge h = mesh_.FindHalfedge(a, b);
    if (!h.IsValid()) {
        /*
         * Edge does not exist.
         */
        return false;
    }

    return (!mesh_.IsBoundary(h) && !mesh_.IsBoundary(mesh_.OppositeHalfedge(h)));
}

/**
 * @brief Computes the area.
 * @param a Vertex used by the operation.
 * @param b Vertex used by the operation.
 * @param c Vertex used by the operation.
 * @return Computed scalar.
 */
Scalar HoleFilling::ComputeArea(Vertex a, Vertex b, Vertex c) const {
    return Sqrnorm(Cross(points_[b] - points_[a], points_[c] - points_[a]));
}

/**
 * @brief Computes the normal.
 * @param a Vertex used by the operation.
 * @param b Vertex used by the operation.
 * @param c Vertex used by the operation.
 * @return Normal.
 */
Point HoleFilling::ComputeNormal(Vertex a, Vertex b, Vertex c) const {
    return Normalize(Cross(points_[b] - points_[a], points_[c] - points_[a]));
}

/**
 * @brief Computes the angle.
 * @param n1 Point used for this operation.
 * @param n2 Point used for this operation.
 * @return Angle.
 */
Scalar HoleFilling::ComputeAngle(const Point& n1, const Point& n2) const {
    return (1.0 - Dot(n1, n2));
}

/**
 * @brief Triangulates the selected boundary and refines the inserted patch.
 * @param h Halfedge handle in the active mesh.
 * @throws InvalidInputException HoleFilling: Invalid halfedge.
 */
void HoleFilling::FillHole(Halfedge h) {
    if (!h.IsValid()) {
        throw InvalidInputException("HoleFilling: Invalid halfedge.");
    }

    /*
     * Is it really a hole?
     */
    if (!mesh_.IsBoundary(h)) {
        auto what = std::string{__func__} + ": Not a boundary halfedge.";
        throw InvalidInputException(what);
    }

    /*
     * Lock vertices/edge that already exist, to be later able to identify the filled-in
     * vertices/edges.
     */
    vlocked_ = mesh_.AddVertexProperty<bool>("HoleFilling:vlocked", false);
    elocked_ = mesh_.AddEdgeProperty<bool>("HoleFilling:elocked", false);
    for (auto v : mesh_.Vertices()) {
        vlocked_.Set(v, true);
    }

    for (auto e : mesh_.Edges()) {
        elocked_.Set(e, true);
    }

    try {
        /*
         * Do minimal triangulation.
         */
        TriangulateHole(h);

        /*
         * Refine filled-in edges.
         */
        Refine();
    } catch (InvalidInputException& e) {
        hole_.clear();
        mesh_.RemoveVertexProperty(vlocked_);
        mesh_.RemoveEdgeProperty(elocked_);

        throw e;
    }

    hole_.clear();
    mesh_.RemoveVertexProperty(vlocked_);
    mesh_.RemoveEdgeProperty(elocked_);
}

/**
 * @brief Fills an open boundary with a consistently oriented triangulation.
 * @param h Halfedge handle in the active mesh.
 */
void HoleFilling::TriangulateHole(Halfedge h) {
    /*
     * Trace hole.
     */
    hole_.clear();
    Halfedge hit = h;
    do {
        hole_.emplace_back(hit);
    } while ((hit = mesh_.NextHalfedge(hit)) != h);
    const int n = hole_.size();

    /*
     * Compute minimal triangulation by dynamic programming.
     */
    weight_.clear();
    weight_.resize(n, std::vector<Weight>(n, Weight()));
    index_.clear();
    index_.resize(n, std::vector<int>(n, 0));

    int    i, j, m, k, imin;
    Weight w, wmin;

    /*
     * Initialize 2-gons.
     */
    for (i = 0; i < n - 1; ++i) {
        weight_[i][i + 1] = Weight(0, 0);
        index_[i][i + 1]  = -1;
    }

    /*
     * N-gons with n>2.
     */
    for (j = 2; j < n; ++j) {
        /*
         * For all n-gons [i,i+j].
         */
        for (i = 0; i < n - j; ++i) {
            k    = i + j;
            wmin = Weight();
            imin = -1;

            /*
             * Find best split i < m < i+j.
             */
            for (m = i + 1; m < k; ++m) {
                w = weight_[i][m] + ComputeWeight(i, m, k) + weight_[m][k];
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

        mesh_.AddTriangle(HoleVertex(start), HoleVertex(split), HoleVertex(end));

        todo.emplace_back(start, split);
        todo.emplace_back(split, end);
    }

    weight_.clear();
    index_.clear();
}

/**
 * @brief Computes the weight.
 * @param i Zero-based element index.
 * @param j Second element index.
 * @param k Component index.
 * @return Weight.
 */
HoleFilling::Weight HoleFilling::ComputeWeight(int i, int j, int k) const {
    const Vertex a = HoleVertex(i);
    const Vertex b = HoleVertex(j);
    const Vertex c = HoleVertex(k);
    Vertex       d;

    /*
     * In an invalid triangulation -> prevent by giving infinite weight.
     */
    if (IsInteriorEdge(a, b) || IsInteriorEdge(b, c) || IsInteriorEdge(c, a)) {
        return {};
    }

    /*
     * Compute area.
     */
    const Scalar area = ComputeArea(a, b, c);

    /*
     * Compute dihedral angles with...
     */
    Scalar      angle(0);
    const Point n = ComputeNormal(a, b, c);
    Point       n2;

    /*
     * ...neighbor to (i,j).
     */
    n2    = (i + 1 == j) ? OppositeNormal(j) : ComputeNormal(a, HoleVertex(index_[i][j]), b);
    angle = std::max(angle, ComputeAngle(n, n2));

    /*
     * ...neighbor to (j,k).
     */
    n2    = (j + 1 == k) ? OppositeNormal(k) : ComputeNormal(b, HoleVertex(index_[j][k]), c);
    angle = std::max(angle, ComputeAngle(n, n2));

    /*
     * ...neighbor to (k,i) if (k,i)==(n-1, 0).
     */
    if (i == 0 && k + 1 == (int)hole_.size()) {
        n2    = OppositeNormal(0);
        angle = std::max(angle, ComputeAngle(n, n2));
    }

    return {angle, area};
}

/**
 * @brief Performs the refine step for halfedge connectivity.
 */
void HoleFilling::Refine() {
    const int n = hole_.size();
    Scalar    l, lmin, lmax;

    /*
     * Compute target edge length.
     */
    l = 0.0;
    for (int i = 0; i < n; ++i) {
        l += Distance(points_[HoleVertex(i)], points_[HoleVertex((i + 1) % n)]);
    }
    l /= (Scalar)n;
    lmin = 0.7 * l;
    lmax = 1.5 * l;

    /*
     * Do some iterations.
     */
    for (int iter = 0; iter < 10; ++iter) {
        SplitLongEdges(lmax);
        CollapseShortEdges(lmin);
        FlipEdges();
        Relax();
    }
    Fair();
}

/**
 * @brief Splits the long edges.
 * @param lmax Lmax.
 */
void HoleFilling::SplitLongEdges(const Scalar lmax) {
    bool ok;
    int  i;

    for (ok = false, i = 0; !ok && i < 10; ++i) {
        ok = true;

        for (auto e : mesh_.Edges()) {
            if (!elocked_[e]) {
                Halfedge     h10 = mesh_.GetHalfedge(e, 0);
                Halfedge     h01 = mesh_.GetHalfedge(e, 1);
                const Point& p0  = points_[mesh_.ToVertex(h10)];
                const Point& p1  = points_[mesh_.ToVertex(h01)];

                if (Distance(p0, p1) > lmax) {
                    mesh_.Split(e, 0.5 * (p0 + p1));
                    ok = false;
                }
            }
        }
    }
}

/**
 * @brief Collapses eligible edges below the requested length threshold.
 * @param lmin Lmin.
 */
void HoleFilling::CollapseShortEdges(const Scalar lmin) {
    bool ok;
    int  i;

    for (ok = false, i = 0; !ok && i < 10; ++i) {
        ok = true;

        for (auto e : mesh_.Edges()) {
            if (!mesh_.IsDeleted(e) && !elocked_[e]) {
                Halfedge     h10 = mesh_.GetHalfedge(e, 0);
                Halfedge     h01 = mesh_.GetHalfedge(e, 1);
                Vertex       v0  = mesh_.ToVertex(h10);
                Vertex       v1  = mesh_.ToVertex(h01);
                const Point& p0  = points_[v0];
                const Point& p1  = points_[v1];

                /*
                 * Edge too short?
                 */
                if (Distance(p0, p1) < lmin) {
                    Halfedge h;
                    if (!vlocked_[v0]) {
                        h = h01;
                    } else if (!vlocked_[v1]) {
                        h = h10;
                    }

                    if (h.IsValid() && mesh_.IsCollapseOk(h)) {
                        mesh_.Collapse(h);
                        ok = false;
                    }
                }
            }
        }
    }

    mesh_.GarbageCollection();
}

/**
 * @brief Flips the edges.
 */
void HoleFilling::FlipEdges() {
    Vertex   v0, v1, v2, v3;
    Halfedge h;
    int      val0, val1, val2, val3;
    int      valOpt0, valOpt1, valOpt2, valOpt3;
    int      ve0, ve1, ve2, ve3, veBefore, veAfter;
    bool     ok;
    int      i;

    for (ok = false, i = 0; !ok && i < 10; ++i) {
        ok = true;

        for (auto e : mesh_.Edges()) {
            if (!elocked_[e]) {
                h  = mesh_.GetHalfedge(e, 0);
                v0 = mesh_.ToVertex(h);
                v2 = mesh_.ToVertex(mesh_.NextHalfedge(h));
                h  = mesh_.GetHalfedge(e, 1);
                v1 = mesh_.ToVertex(h);
                v3 = mesh_.ToVertex(mesh_.NextHalfedge(h));

                val0 = mesh_.Valence(v0);
                val1 = mesh_.Valence(v1);
                val2 = mesh_.Valence(v2);
                val3 = mesh_.Valence(v3);

                valOpt0 = (mesh_.IsBoundary(v0) ? 4 : 6);
                valOpt1 = (mesh_.IsBoundary(v1) ? 4 : 6);
                valOpt2 = (mesh_.IsBoundary(v2) ? 4 : 6);
                valOpt3 = (mesh_.IsBoundary(v3) ? 4 : 6);

                ve0 = (val0 - valOpt0);
                ve1 = (val1 - valOpt1);
                ve2 = (val2 - valOpt2);
                ve3 = (val3 - valOpt3);

                veBefore = ve0 * ve0 + ve1 * ve1 + ve2 * ve2 + ve3 * ve3;

                --val0;
                --val1;
                ++val2;
                ++val3;

                ve0 = (val0 - valOpt0);
                ve1 = (val1 - valOpt1);
                ve2 = (val2 - valOpt2);
                ve3 = (val3 - valOpt3);

                veAfter = ve0 * ve0 + ve1 * ve1 + ve2 * ve2 + ve3 * ve3;

                if (veBefore > veAfter && mesh_.IsFlipOk(e)) {
                    mesh_.Flip(e);
                    ok = false;
                }
            }
        }
    }
}

/**
 * @brief Relaxes the current parameterization with fixed boundary constraints.
 */
void HoleFilling::Relax() {
    /*
     * Properties.
     */
    VertexProperty<int> idx = mesh_.AddVertexProperty<int>("HoleFilling:idx", -1);

    /*
     * Collect free vertices.
     */
    std::vector<Vertex> vertices;
    vertices.reserve(mesh_.VerticesCount());
    for (auto v : mesh_.Vertices()) {
        if (!vlocked_[v]) {
            idx.Set(v, vertices.size());
            vertices.emplace_back(v);
        }
    }
    const int n = vertices.size();

    /*
     * Setup matrix & rhs.
     */
    Eigen::MatrixXd B(n, 3);
    using Triplet = Eigen::Triplet<double>;
    std::vector<Triplet> triplets;
    for (int i = 0; i < n; ++i) {
        Vertex v = vertices[i];
        Point  b(0, 0, 0);
        Scalar c(0);

        for (auto vv : mesh_.Vertices(v)) {
            if (vlocked_[vv]) {
                b += points_[vv];
            } else {
                triplets.emplace_back(i, idx[vv], -1.0);
            }
            ++c;
        }

        if (vlocked_[v]) {
            b -= c * points_[v];
        } else {
            triplets.emplace_back(i, idx[v], c);
        }

        B.row(i) = (Eigen::Vector3d)b;
    }

    /*
     * Solve least squares system.
     */
    using SparseMatrix = Eigen::SparseMatrix<double>;
    SparseMatrix A(n, n);
    A.setFromTriplets(triplets.begin(), triplets.end());
    Eigen::SimplicialLDLT<SparseMatrix> solver(A);
    Eigen::MatrixXd                     coordinates = solver.solve(B);

    if (solver.info() != Eigen::Success) {
        mesh_.RemoveVertexProperty(idx);
        auto what = std::string{__func__} + ": Failed to solve linear system.";
        throw SolverException(what);
    }

    /*
     * Copy solution to mesh vertices.
     */
    for (int i = 0; i < n; ++i) {
        points_.Set(vertices[i], coordinates.row(i));
    }

    mesh_.RemoveVertexProperty(idx);
}

/**
 * @brief Smooths the selected region under the prescribed constraints.
 */
void HoleFilling::Fair() {
    /*
     * Did the refinement insert new vertices?
     */
    bool newVertices = false;
    for (auto v : mesh_.Vertices()) {
        if (!vlocked_[v]) {
            newVertices = true;
        }
    }
    if (!newVertices) {
        return;
    }

    /*
     * Convert non-locked into selection.
     */
    auto vsel = mesh_.EnsureVertexProperty<bool>("v:selected");
    for (auto v : mesh_.Vertices()) {
        vsel.Set(v, !vlocked_[v]);
    }

    try {
        /*
         * Fair new vertices.
         */
        MinimizeCurvature(mesh_);
    } catch (SolverException& e) {
        mesh_.RemoveVertexProperty(vsel);
        throw e;
    }

    mesh_.RemoveVertexProperty(vsel);
}
}

/**
 * @brief Triangulates the selected boundary and refines the inserted patch.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param h Halfedge handle in the active mesh.
 */
void FillHole(Mesh& mesh, Halfedge h) {
    HoleFilling(mesh).FillHole(h);
}

}
