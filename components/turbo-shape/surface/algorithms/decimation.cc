/**
 * @file decimation.cc
 * @brief Decimation for halfedge mesh.
 */

#include "decimation.h"

#include "collapse-guard.h"
#include "misc.h"
#include "normals.h"
#include "heap.h"
#include "quadric.h"
#include "normal-cone.h"
#include "heap-interface.h"

namespace XOS::TS::Surface {

namespace {
using Detail::Heap;
using Detail::HeapInterface;
using Detail::NormalCone;
using Detail::Quadric;

/**
 * @brief Decimation for halfedge connectivity.
 */
class Decimation {
public:

    /**
     * @brief Initializes the decimation from the supplied parameters.
     * @param mesh Surface mesh whose connectivity and properties participate in the operation.
     */
    Decimation(Mesh& mesh);

    /**
     * @brief Releases the resources held by this decimation.
     */
    ~Decimation();

    /**
     * @brief Prepares the state needed for subsequent operations.
     * @param aspectRatio Aspect ratio.
     * @param edgeLength Edge length.
     * @param maxValence Max valence.
     * @param normalDeviation Normal deviation.
     * @param hausdorffError Hausdorff error.
     * @param seamThreshold Seam threshold.
     * @param seamAngleDeviation Seam angle deviation.
     */
    void Initialize(
        Scalar       aspectRatio        = 0.0,
        Scalar       edgeLength         = 0.0,
        unsigned int maxValence         = 0,
        Scalar       normalDeviation    = 0.0,
        Scalar       hausdorffError     = 0.0,
        Scalar       seamThreshold      = 1e-2,
        Scalar       seamAngleDeviation = 1);

    /**
     * @brief Collapses admissible edges in order of increasing quadric error.
     * @param nVertices Number of vertices.
     * @param guard Optional live contact check for an endpoint-only simplification.
     */
    void Decimate(unsigned int nVertices, Detail::CollapseGuard* guard = nullptr);

private:

    /**
     * @brief Collapse data for halfedge connectivity.
     */
    struct CollapseData {
        /**
         * @brief Initializes the collapse data from the supplied parameters.
         * @param sm Mesh used for this operation.
         * @param h Halfedge handle in the active mesh.
         */
        CollapseData(Mesh& sm, Halfedge h);

        /**
         * @brief Surface mesh used by the current operation.
         */
        Mesh& mesh_;

        /**
         * @brief Halfedge to be collapsed.
         */
        Halfedge v0v1_;

        /**
         * @brief Reverse halfedge.
         */
        Halfedge v1v0_;

        /**
         * @brief Vertex to be removed.
         */
        Vertex v0_;

        /**
         * @brief Remaining vertex.
         */
        Vertex v1_;

        /**
         * @brief Left face.
         */
        Face fl_;

        /**
         * @brief Right face.
         */
        Face fr_;

        /**
         * @brief Left vertex.
         */
        Vertex vl_;

        /**
         * @brief Right vertex.
         */
        Vertex vr_;

        /**
         * @brief V1vl, Vlv0, V0vr, Vrv1.
         */
        Halfedge v1vl_, vlv0_, v0vr_, vrv1_;
    };

    /*
     * Heap interface.
     */
    using PriorityQueue = Heap<Vertex, HeapInterface>;

    using Points = std::vector<Point>;

    /**
     * @brief Put the vertex v in the priority queue.
     * @param queue Queue.
     * @param v Vertex handle in the active mesh.
     */
    void EnqueueVertex(PriorityQueue& queue, Vertex v);

    /**
     * @brief Is collapsing the halfedge h allowed?
     * @param cd Collapse data used for this operation.
     * @return True when the decimation is collapse legal.
     */
    bool IsCollapseLegal(const CollapseData& cd);

    /**
     * @brief Are texture seams preserved if h is collapsed?
     * @param h Halfedge handle in the active mesh.
     * @return True if the requested operation succeeds.
     */
    bool TexcoordCheck(Halfedge h);

    /**
     * @brief What is the priority of collapsing the halfedge h.
     * @param cd Collapse data used for this operation.
     * @return Priority.
     */
    float Priority(const CollapseData& cd);

    /**
     * @brief Preprocess halfedge collapse.
     * @param cd Collapse data used for this operation.
     */
    void PreprocessCollapse(const CollapseData& cd);

    /**
     * @brief Postprocess halfedge collapse.
     * @param cd Collapse data used for this operation.
     */
    void PostprocessCollapse(const CollapseData& cd);

    /**
     * @brief Compute aspect ratio for face f.
     * @param f Face handle in the active mesh.
     * @return Aspect ratio.
     */
    Scalar AspectRatio(Face f) const;

    /**
     * @brief Compute distance from point p to triangle f.
     * @param f Face handle in the active mesh.
     * @param p Point in model coordinates.
     * @return Euclidean distance in model units.
     */
    Scalar Distance(Face f, const Point& p) const;

    /**
     * @brief Surface mesh used by the current operation.
     */
    Mesh& mesh_;

    /**
     * @brief Flag controlling initialized.
     */
    bool initialized_{false};

    /**
     * @brief Penalize long collapses when preparing the coarse grid of a scan.
     */
    double edge_weight_{0.};

    /**
     * @brief Vpriority.
     */
    VertexProperty<float> vpriority_;

    /**
     * @brief Vtarget.
     */
    VertexProperty<Halfedge> vtarget_;

    /**
     * @brief Heap pos.
     */
    VertexProperty<int> heap_pos_;

    /**
     * @brief Vquadric.
     */
    VertexProperty<Quadric> vquadric_;

    /**
     * @brief Normal cone.
     */
    FaceProperty<NormalCone> normal_cone_;

    /**
     * @brief Face points.
     */
    FaceProperty<Points> face_points_;

    /**
     * @brief Vpoint.
     */
    VertexProperty<Point> vpoint_;

    /**
     * @brief Fnormal.
     */
    FaceProperty<Point> fnormal_;

    /**
     * @brief Flag controlling vselected.
     */
    VertexProperty<bool> vselected_;

    /**
     * @brief Flag controlling vfeature.
     */
    VertexProperty<bool> vfeature_;

    /**
     * @brief Flag controlling efeature.
     */
    EdgeProperty<bool> efeature_;

    /**
     * @brief Flag controlling texture seams.
     */
    EdgeProperty<bool> texture_seams_;

    /**
     * @brief Whether the current instance has selection.
     */
    bool has_selection_{false};

    /**
     * @brief Whether the current instance has features.
     */
    bool has_features_{false};

    /**
     * @brief Normal deviation.
     */
    Scalar normal_deviation_;

    /**
     * @brief Hausdorff error.
     */
    Scalar hausdorff_error_;

    /**
     * @brief Aspect ratio.
     */
    Scalar aspect_ratio_;

    /**
     * @brief Edge length.
     */
    Scalar edge_length_;

    /**
     * @brief Seam threshold.
     */
    Scalar seam_threshold_;

    /**
     * @brief Seam angle deviation.
     */
    Scalar seam_angle_deviation_;

    /**
     * @brief Maximum valence.
     */
    unsigned int max_valence_;
};

/**
 * @brief Initializes the decimation from the supplied parameters.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @throws InvalidInputException Input is not a triangle mesh.
 */
Decimation::Decimation(Mesh& mesh) : mesh_(mesh) {
    if (!mesh_.IsTriangleMesh()) {
        throw InvalidInputException("Input is not a triangle mesh!");
    }

    aspect_ratio_     = 0;
    edge_length_      = 0;
    max_valence_      = 0;
    normal_deviation_ = 0;
    hausdorff_error_  = 0;

    seam_threshold_       = 1e-2;
    seam_angle_deviation_ = 0.99;

    /*
     * Add properties.
     */
    vquadric_      = mesh_.AddVertexProperty<Quadric>("v:quadric");
    texture_seams_ = mesh_.EnsureEdgeProperty<bool>("e:seam", false);

    /*
     * Get properties.
     */
    vpoint_ = mesh_.EnsureVertexProperty<Point>("v:point");

    /*
     * Compute face normals.
     */
    FaceNormals(mesh_);
    fnormal_ = mesh_.EnsureFaceProperty<Normal>("f:normal");
}

/**
 * @brief Releases the resources held by this decimation.
 */
Decimation::~Decimation() {
    /*
     * Remove added properties.
     */
    mesh_.RemoveVertexProperty(vquadric_);
    mesh_.RemoveFaceProperty(normal_cone_);
    mesh_.RemoveFaceProperty(face_points_);
    mesh_.RemoveEdgeProperty(texture_seams_);
}

/**
 * @brief Prepares the state needed for subsequent operations.
 * @param aspectRatio Aspect ratio.
 * @param edgeLength Edge length.
 * @param maxValence Max valence.
 * @param normalDeviation Normal deviation.
 * @param hausdorffError Hausdorff error.
 * @param seamThreshold Seam threshold.
 * @param seamAngleDeviation Seam angle deviation.
 */
void Decimation::Initialize(
    Scalar       aspectRatio,
    Scalar       edgeLength,
    unsigned int maxValence,
    Scalar       normalDeviation,
    Scalar       hausdorffError,
    Scalar       seamThreshold,
    Scalar       seamAngleDeviation) {
    /*
     * Store parameters.
     */
    aspect_ratio_         = aspectRatio;
    max_valence_          = maxValence;
    edge_length_          = edgeLength;
    normal_deviation_     = normalDeviation / 180.0 * M_PI;
    hausdorff_error_      = hausdorffError;
    seam_threshold_       = seamThreshold;
    seam_angle_deviation_ = (180.0 - seamAngleDeviation) / 180.0;

    /*
     * Properties.
     */
    if (normal_deviation_ > 0.0) {
        normal_cone_ = mesh_.EnsureFaceProperty<NormalCone>("f:normalCone");
    } else {
        mesh_.RemoveFaceProperty(normal_cone_);
    }
    if (hausdorffError > 0.0) {
        face_points_ = mesh_.EnsureFaceProperty<Points>("f:points");
    } else {
        mesh_.RemoveFaceProperty(face_points_);
    }

    /*
     * Vertex selection.
     */
    has_selection_ = false;
    vselected_     = mesh_.GetVertexProperty<bool>("v:selected");
    if (vselected_) {
        for (auto v : mesh_.Vertices()) {
            if (vselected_[v]) {
                has_selection_ = true;
                break;
            }
        }
    }

    /*
     * Feature vertices/edges.
     */
    has_features_ = false;
    vfeature_     = mesh_.GetVertexProperty<bool>("v:feature");
    efeature_     = mesh_.GetEdgeProperty<bool>("e:feature");
    if (vfeature_ && efeature_) {
        for (auto v : mesh_.Vertices()) {
            if (vfeature_[v]) {
                has_features_ = true;
                break;
            }
        }
    }

    /*
     * Initialize quadrics.
     */
    for (auto v : mesh_.Vertices()) {
        if (!vquadric_[v].empty()) {
            vquadric_(v, true).clear();
        }

        if (!mesh_.IsIsolated(v)) {
            auto data = vquadric_[v];
            for (auto f : mesh_.Faces(v)) {
                data += Quadric(fnormal_[f], vpoint_[v]);
            }
            vquadric_.Set(v, data);
        }
    }

    /*
     * Initialize normal cones.
     */
    if (normal_deviation_) {
        for (auto f : mesh_.Faces()) {
            normal_cone_.Set(f, NormalCone(fnormal_[f]));
        }
    }

    /*
     * Initialize faces' point list.
     */
    if (hausdorff_error_) {
        for (auto f : mesh_.Faces()) {
            if (!face_points_[f].empty()) {
                auto& ref = face_points_(f, true);
                ref.clear();
                ref.shrink_to_fit();
            }
        }
    }

    /*
     * Detect texture seams.
     */
    auto texcoords = mesh_.GetHalfedgeProperty<TexCoord>("h:tex");
    if (texcoords) {
        for (auto e : mesh_.Edges()) {
            /*
             * Texcoords are stored in halfedge pointing towards a vertex.
             */
            Halfedge h0 = mesh_.GetHalfedge(e, 0);

            /*
             * Opposite halfedge.
             */
            Halfedge h1 = mesh_.GetHalfedge(e, 1);

            /*
             * Start point edge 0.
             */
            Halfedge h0p = mesh_.PrevHalfedge(h0);

            /*
             * Start point edge 1.
             */
            Halfedge h1p = mesh_.PrevHalfedge(h1);

            /*
             * The corresponding edge is a texture seam.
             */
            if (Norm(texcoords[h1] - texcoords[h0p]) > seam_threshold_ ||
                Norm(texcoords[h0] - texcoords[h1p]) > seam_threshold_) {
                texture_seams_.Set(e, true);
            } else {
                texture_seams_.Set(e, false);
            }
        }
    }

    initialized_ = true;
}

/**
 * @brief Collapses admissible edges in order of increasing quadric error.
 * @param nVertices Number of vertices.
 * @param guard Optional triangle index kept in sync with every successful collapse.
 */
void Decimation::Decimate(unsigned int nVertices, Detail::CollapseGuard* guard) {
    /*
     * Make sure the decimator is initialized.
     */
    if (!initialized_) {
        Initialize();
    }

    /*
     * Guarded reduction trades endpoint travel against plane error.
     * The tighter aspect-ratio pass also favors shorter collapses.
     * Ordinary decimation retains the original plane metric.
     */
    edge_weight_ = guard ? (aspect_ratio_ <= 4 ? 16. : 12.) : 0.;
    std::vector<Vertex> oneRing;

    /*
     * Add properties for priority queue.
     */
    vpriority_ = mesh_.AddVertexProperty<float>("v:prio");
    heap_pos_  = mesh_.AddVertexProperty<int>("v:heap");
    vtarget_   = mesh_.AddVertexProperty<Halfedge>("v:target");

    /*
     * Build priority queue.
     */
    HeapInterface hi(vpriority_, heap_pos_);
    PriorityQueue queue(hi);
    queue.reserve(mesh_.VerticesCount());
    for (auto v : mesh_.Vertices()) {
        queue.ResetHeapPosition(v);
        EnqueueVertex(queue, v);
    }

    auto nv = mesh_.VerticesCount();
    while (nv > nVertices && !queue.empty()) {
        auto v = queue.front();
        queue.pop_front();
        auto         h = vtarget_[v];
        CollapseData cd(mesh_, h);

        /*
         * Check this (again).
         */
        if (!mesh_.IsCollapseOk(h)) {
            continue;
        }

        /*
         * Are texture seams preserved?
         */
        if (!TexcoordCheck(cd.v0v1_)) {
            continue;
        }

        /*
         * Store one-ring.
         */
        oneRing.clear();
        for (auto vv : mesh_.Vertices(cd.v0_)) {
            oneRing.push_back(vv);
        }

        /*
         * Preprocessing -> adjust texcoords.
         */
        if (guard && !guard->Accept(mesh_, h)) {
            continue;
        }
        PreprocessCollapse(cd);

        /*
         * Perform collapse.
         */
        mesh_.Collapse(h);
        --nv;

        /*
         * Postprocessing, e.g., update quadrics.
         */
        PostprocessCollapse(cd);

        /*
         * Update queue.
         */
        for (auto vv : oneRing) {
            EnqueueVertex(queue, vv);
        }
    }

    mesh_.GarbageCollection();
    mesh_.RemoveVertexProperty(vpriority_);
    mesh_.RemoveVertexProperty(heap_pos_);
    mesh_.RemoveVertexProperty(vtarget_);
}

/**
 * @brief Updates the cheapest legal collapse for a vertex in the priority queue.
 * @param queue Queue.
 * @param v Vertex handle in the active mesh.
 */
void Decimation::EnqueueVertex(PriorityQueue& queue, Vertex v) {
    float    prio, minPrio(std::numeric_limits<float>::max());
    Halfedge minH;

    for (auto h : mesh_.Halfedges(v)) {
        CollapseData cd(mesh_, h);
        if (IsCollapseLegal(cd)) {
            prio = Priority(cd);
            if (prio != -1.0 && prio < minPrio) {
                minPrio = prio;
                minH    = h;
            }
        }
    }

    /*
     * Target found -> put vertex on heap.
     */
    if (minH.IsValid()) {
        vpriority_.Set(v, minPrio);

        vtarget_.Set(v, minH);

        if (queue.IsStored(v)) {
            queue.Update(v);
        } else {
            queue.insert(v);
        }
    }

    /*
     * Not valid -> remove from heap.
     */
    else {
        if (queue.IsStored(v)) {
            queue.Remove(v);
        }

        vpriority_.Set(v, -1);

        vtarget_.Set(v, minH);
    }
}

/**
 * @brief Tests whether the decimation is collapse legal.
 * @param cd Collapse data used for this operation.
 * @return True when the decimation is collapse legal.
 */
bool Decimation::IsCollapseLegal(const CollapseData& cd) {
    /*
     * Test selected vertices.
     */
    if (has_selection_) {
        if (!vselected_[cd.v0_]) {
            return false;
        }
    }

    /*
     * Test features.
     */
    if (has_features_) {
        if (vfeature_[cd.v0_] && !efeature_[mesh_.GetEdge(cd.v0v1_)]) {
            return false;
        }

        if (cd.vl_.IsValid() && efeature_[mesh_.GetEdge(cd.vlv0_)]) {
            return false;
        }

        if (cd.vr_.IsValid() && efeature_[mesh_.GetEdge(cd.v0vr_)]) {
            return false;
        }
    }

    /*
     * Do not collapse boundary vertices to interior vertices.
     */
    if (mesh_.IsBoundary(cd.v0_) && !mesh_.IsBoundary(cd.v1_)) {
        return false;
    }

    /*
     * There should be at least 2 incident faces at v0.
     */
    if (mesh_.CwRotatedHalfedge(mesh_.CwRotatedHalfedge(cd.v0v1_)) == cd.v0v1_) {
        return false;
    }

    /*
     * Topological check.
     */
    if (!mesh_.IsCollapseOk(cd.v0v1_)) {
        return false;
    }

    /*
     * Are texture seams preserved?
     */
    if (!TexcoordCheck(cd.v0v1_)) {
        return false;
    }

    /*
     * Check maximal valence.
     */
    if (max_valence_ > 0) {
        auto val0 = mesh_.Valence(cd.v0_);
        auto val1 = mesh_.Valence(cd.v1_);
        auto val  = val0 + val1 - 1;
        if (cd.fl_.IsValid()) {
            --val;
        }
        if (cd.fr_.IsValid()) {
            --val;
        }
        if (val > max_valence_ && !(val < std::max(val0, val1))) {
            return false;
        }
    }

    /*
     * Remember the positions of the endpoints.
     */
    const Point p0 = vpoint_[cd.v0_];
    const Point p1 = vpoint_[cd.v1_];

    /*
     * Check for maximum edge length.
     */
    if (edge_length_) {
        for (auto v : mesh_.Vertices(cd.v0_)) {
            if (v != cd.v1_ && v != cd.vl_ && v != cd.vr_) {
                if (Norm(vpoint_[v] - p1) > edge_length_) {
                    return false;
                }
            }
        }
    }

    /*
     * Check for flipping normals.
     */
    if (normal_deviation_ == 0.0) {
        vpoint_.Set(cd.v0_, p1);

        for (auto f : mesh_.Faces(cd.v0_)) {
            if (f != cd.fl_ && f != cd.fr_) {
                Normal n0 = fnormal_[f];
                Normal n1 = FaceNormal(mesh_, f);
                if (Dot(n0, n1) < 0.0) {
                    vpoint_.Set(cd.v0_, p0);
                    return false;
                }
            }
        }

        vpoint_.Set(cd.v0_, p0);
    }

    /*
     * Check normal cone.
     */
    else {
        vpoint_.Set(cd.v0_, p1);

        Face fll, frr;
        if (cd.vl_.IsValid()) {
            fll = mesh_.GetFace(mesh_.OppositeHalfedge(mesh_.PrevHalfedge(cd.v0v1_)));
        }
        if (cd.vr_.IsValid()) {
            frr = mesh_.GetFace(mesh_.OppositeHalfedge(mesh_.NextHalfedge(cd.v1v0_)));
        }

        for (auto f : mesh_.Faces(cd.v0_)) {
            if (f != cd.fl_ && f != cd.fr_) {
                NormalCone nc = normal_cone_[f];
                nc.Merge(FaceNormal(mesh_, f));

                if (f == fll) {
                    nc.Merge(normal_cone_[cd.fl_]);
                }
                if (f == frr) {
                    nc.Merge(normal_cone_[cd.fr_]);
                }

                if (nc.Angle() > 0.5 * normal_deviation_) {
                    vpoint_.Set(cd.v0_, p0);

                    return false;
                }
            }
        }

        vpoint_.Set(cd.v0_, p0);
    }

    /*
     * Check aspect ratio.
     */
    if (aspect_ratio_) {
        Scalar ar0(0), ar1(0);

        for (auto f : mesh_.Faces(cd.v0_)) {
            if (f != cd.fl_ && f != cd.fr_) {
                /*
                 * Worst aspect ratio after collapse.
                 */
                vpoint_.Set(cd.v0_, p1);

                ar1 = std::max(ar1, AspectRatio(f));

                /*
                 * Worst aspect ratio before collapse.
                 */
                vpoint_.Set(cd.v0_, p0);

                ar0 = std::max(ar0, AspectRatio(f));
            }
        }

        /*
         * Aspect ratio is too bad, and it does also not improve.
         */
        if (ar1 > aspect_ratio_ && ar1 > ar0) {
            return false;
        }
    }

    /*
     * Check Hausdorff error.
     */
    if (hausdorff_error_) {
        Points points;
        bool   ok;

        /*
         * Collect points to be tested.
         */
        for (auto f : mesh_.Faces(cd.v0_)) {
            std::copy(face_points_[f].begin(), face_points_[f].end(), std::back_inserter(points));
        }
        points.push_back(vpoint_[cd.v0_]);

        /*
         * Test points against all faces.
         */
        vpoint_.Set(cd.v0_, p1);

        for (auto point : points) {
            ok = false;

            for (auto f : mesh_.Faces(cd.v0_)) {
                if (f != cd.fl_ && f != cd.fr_) {
                    if (Distance(f, point) < hausdorff_error_) {
                        ok = true;
                        break;
                    }
                }
            }

            if (!ok) {
                vpoint_.Set(cd.v0_, p0);

                return false;
            }
        }

        vpoint_.Set(cd.v0_, p0);
    }

    /*
     * Collapse passed all tests -> ok.
     */
    return true;
}

/**
 * @brief Tests whether a collapse preserves the surrounding texture seams.
 * @param h Halfedge handle in the active mesh.
 * @return True if the requested operation succeeds.
 */
bool Decimation::TexcoordCheck(Halfedge h) {
    auto texcoords = mesh_.GetHalfedgeProperty<TexCoord>("h:tex");
    if (!texcoords) {
        /*
         * No texture coordinates -> skip texture seam tests.
         */
        return true;
    }

    auto textureSeams = mesh_.EnsureEdgeProperty<bool>("e:seam");
    if (!textureSeams) {
        /*
         * No seams found -> skip seam tests.
         */
        return true;
    }

    Halfedge o(mesh_.OppositeHalfedge(h));
    Vertex   v0(mesh_.ToVertex(o));

    if (!textureSeams[mesh_.GetEdge(h)]) {
        /*
         * V0v1 is not a texture seam.
         */
        for (auto he : mesh_.Halfedges(v0)) {
            if (he == h) {
                continue;
            }

            if (textureSeams[mesh_.GetEdge(he)]) {
                return false;
            }
        }

        return true;
    }

    /*
     * Count number of adjacent texture seam edges.
     */
    int nrSeamEdges = 0;
    for (auto he : mesh_.Halfedges(v0)) {
        if (textureSeams[mesh_.GetEdge(he)]) {
            nrSeamEdges++;
        }
    }

    /*
     * -> v0 must not be moved.
     */
    if (nrSeamEdges > 2) {
        return false;
    }

    Halfedge seam1 = h, seam2 = mesh_.PrevHalfedge(h);
    while (seam2.Index() != o.Index()) {
        if (textureSeams[mesh_.GetEdge(seam2)]) {
            auto s1 = Normalize(texcoords[seam1] - texcoords[mesh_.PrevHalfedge(seam1)]);
            auto s2 = Normalize(texcoords[seam2] - texcoords[mesh_.PrevHalfedge(seam2)]);

            /*
             * Opposite uvs.
             */
            Halfedge oSeam1 = mesh_.OppositeHalfedge(seam1);
            Halfedge oSeam2 = mesh_.OppositeHalfedge(seam2);
            auto     o1     = Normalize(texcoords[oSeam1] - texcoords[mesh_.PrevHalfedge(oSeam1)]);
            auto     o2     = Normalize(texcoords[oSeam2] - texcoords[mesh_.PrevHalfedge(oSeam2)]);

            /*
             * Check if the angle between the seam edge to be collapsed and the seam edge prolonged
             * is smaller than the allowed deviation.
             */
            if (Dot(s1, s2) < seam_angle_deviation_ || Dot(o1, o2) < seam_angle_deviation_) {
                /*
                 * Angle is too large -> don't collapse this edge.
                 */
                return false;
            }
        }
        seam2 = mesh_.PrevHalfedge(mesh_.OppositeHalfedge(seam2));
    }

    /*
     * Passed all tests.
     */
    return true;
}

/**
 * @brief Evaluates the cost of the proposed edge collapse.
 * @param cd Collapse data used for this operation.
 * @return Priority.
 */
float Decimation::Priority(const CollapseData& cd) {
    /*
     * Flat regions have nearly zero plane error even across long spans.
     * A squared length term keeps coarse samples distributed over the scan.
     */
    Quadric quadric = vquadric_[cd.v0_];
    quadric += vquadric_[cd.v1_];
    if (edge_weight_ > 0.) {
        const auto delta = vpoint_[cd.v1_] - vpoint_[cd.v0_];
        return static_cast<float>(
            std::max(0., double(quadric(vpoint_[cd.v1_]))) + edge_weight_ * Dot(delta, delta));
    }
    return quadric(vpoint_[cd.v1_]);
}

/**
 * @brief Preserves affected properties before collapsing an edge.
 * @param cd Collapse data used for this operation.
 */
void Decimation::PreprocessCollapse(const CollapseData& cd) {
    Halfedge h = cd.v0v1_;
    Halfedge o = mesh_.OppositeHalfedge(h);
    Halfedge v1v2, v2v1, v0v2;

    /*
     * Move texcoords in correct halfedge before collapsing an edge.
     */
    auto texcoords = mesh_.GetHalfedgeProperty<TexCoord>("h:tex");
    if (texcoords) {
        auto     textureSeams = mesh_.EnsureEdgeProperty<bool>("e:seam", false);
        Halfedge hit          = h;
        bool     isFirstSide  = true;

        /*
         * Which texcoord must be saved depends on the side of the texture seam.
         */
        for (size_t i = 0; i < mesh_.Valence(mesh_.ToVertex(o)) - 1; ++i) {
            hit = mesh_.PrevHalfedge(hit);
            if (isFirstSide) {
                texcoords.Set(hit, texcoords[h]);
            } else if (!isFirstSide) {
                texcoords.Set(hit, texcoords[mesh_.PrevHalfedge(o)]);
            }

            if (textureSeams[mesh_.GetEdge(hit)]) {
                isFirstSide = false;

                /*
                 * Loop case 1.
                 */
                if (mesh_.ToVertex(mesh_.NextHalfedge(h)) == mesh_.FromVertex(hit)) {
                    v1v2 = mesh_.NextHalfedge(h);

                    texcoords.Set(mesh_.OppositeHalfedge(v1v2), texcoords[hit]);

                    texcoords.Set(v1v2, texcoords[mesh_.OppositeHalfedge(hit)]);

                    textureSeams.Set(mesh_.GetEdge(v1v2), true);
                }

                /*
                 * Loop case 2.
                 */
                if (mesh_.ToVertex(mesh_.NextHalfedge(o)) == mesh_.FromVertex(hit)) {
                    v2v1 = mesh_.PrevHalfedge(o);
                    v0v2 = mesh_.OppositeHalfedge(hit);

                    texcoords.Set(mesh_.OppositeHalfedge(v2v1), texcoords[v0v2]);

                    texcoords.Set(v2v1, texcoords[hit]);

                    textureSeams.Set(mesh_.GetEdge(v2v1), true);
                }
            }
            hit = mesh_.OppositeHalfedge(hit);
        }
    }
}

/**
 * @brief Updates local properties and priorities after an edge collapse.
 * @param cd Collapse data used for this operation.
 */
void Decimation::PostprocessCollapse(const CollapseData& cd) {
    /*
     * Update error quadrics.
     */
    {
        auto data = vquadric_[cd.v1_];
        data += vquadric_[cd.v0_];
        vquadric_.Set(cd.v1_, data);
    }

    /*
     * Update normal cones.
     */
    if (normal_deviation_) {
        for (auto f : mesh_.Faces(cd.v1_)) {
            normal_cone_(f, true).Merge(FaceNormal(mesh_, f));
        }

        if (cd.vl_.IsValid()) {
            Face f = mesh_.GetFace(cd.v1vl_);
            if (f.IsValid()) {
                normal_cone_(f, true).Merge(normal_cone_[cd.fl_]);
            }
        }

        if (cd.vr_.IsValid()) {
            Face f = mesh_.GetFace(cd.vrv1_);
            if (f.IsValid()) {
                normal_cone_(f, true).Merge(normal_cone_[cd.fr_]);
            }
        }
    }

    /*
     * Update Hausdorff error.
     */
    if (hausdorff_error_) {
        Points points;

        /*
         * Collect points to be distributed.
         */

        /*
         * Points of v1's one-ring.
         */
        for (auto f : mesh_.Faces(cd.v1_)) {
            std::copy(face_points_[f].begin(), face_points_[f].end(), std::back_inserter(points));

            if (!face_points_[f].empty()) {
                face_points_(f, true).clear();
            }
        }

        /*
         * Points of the 2 removed triangles.
         */
        if (cd.fl_.IsValid()) {
            std::copy(
                face_points_[cd.fl_].begin(),
                face_points_[cd.fl_].end(),
                std::back_inserter(points));

            {
                if (!face_points_[cd.fl_].empty()) {
                    auto& ref = face_points_(cd.fl_, true);
                    ref.clear();
                    ref.shrink_to_fit();
                }
            }
        }
        if (cd.fr_.IsValid()) {
            std::copy(
                face_points_[cd.fr_].begin(),
                face_points_[cd.fr_].end(),
                std::back_inserter(points));

            {
                if (!face_points_[cd.fr_].empty()) {
                    auto& ref = face_points_(cd.fr_, true);
                    ref.clear();
                    ref.shrink_to_fit();
                }
            }
        }

        /*
         * The removed vertex.
         */
        points.push_back(vpoint_[cd.v0_]);

        /*
         * Test points against all faces.
         */
        Scalar d, dd;
        Face   ff;

        for (auto point : points) {
            dd = std::numeric_limits<Scalar>::max();

            for (auto f : mesh_.Faces(cd.v1_)) {
                d = Distance(f, point);
                if (d < dd) {
                    ff = f;
                    dd = d;
                }
            }

            face_points_(ff, true).push_back(point);
        }
    }
}

/**
 * @brief Measures the ratio between the longest and shortest dimensions.
 * @param f Face handle in the active mesh.
 * @return Aspect ratio.
 */
Scalar Decimation::AspectRatio(Face f) const {
    /*
     * Min height is area/maxLength aspect ratio = length / height = length * length / area.
     */
    auto fvit = mesh_.Vertices(f);

    const Point p0 = vpoint_[*fvit];
    const Point p1 = vpoint_[*(++fvit)];
    const Point p2 = vpoint_[*(++fvit)];

    const Point d0 = p0 - p1;
    const Point d1 = p1 - p2;
    const Point d2 = p2 - p0;

    const Scalar l0 = Sqrnorm(d0);
    const Scalar l1 = Sqrnorm(d1);
    const Scalar l2 = Sqrnorm(d2);

    /*
     * Max squared edge length.
     */
    const Scalar l = std::max(l0, std::max(l1, l2));

    /*
     * Triangle area.
     */
    Scalar a = Norm(Cross(d0, d1));

    return l / a;
}

/**
 * @brief Computes the Euclidean distance in model coordinates.
 * @param f Face handle in the active mesh.
 * @param p Point in model coordinates.
 * @return Euclidean distance in model units.
 */
Scalar Decimation::Distance(Face f, const Point& p) const {
    auto fvit = mesh_.Vertices(f);

    const Point p0 = vpoint_[*fvit];
    const Point p1 = vpoint_[*(++fvit)];
    const Point p2 = vpoint_[*(++fvit)];

    Point n;

    return DistPointTriangle(p, p0, p1, p2, n);
}

/**
 * @brief Performs the collapse data step for halfedge connectivity.
 * @param sm Mesh used for this operation.
 * @param h Halfedge handle in the active mesh.
 */
Decimation::CollapseData::CollapseData(Mesh& sm, Halfedge h) : mesh_(sm) {
    v0v1_ = h;
    v1v0_ = mesh_.OppositeHalfedge(v0v1_);
    v0_   = mesh_.ToVertex(v1v0_);
    v1_   = mesh_.ToVertex(v0v1_);
    fl_   = mesh_.GetFace(v0v1_);
    fr_   = mesh_.GetFace(v1v0_);

    /*
     * Get vl_.
     */
    if (fl_.IsValid()) {
        v1vl_ = mesh_.NextHalfedge(v0v1_);
        vlv0_ = mesh_.NextHalfedge(v1vl_);
        vl_   = mesh_.ToVertex(v1vl_);
    }

    /*
     * Get vr_.
     */
    if (fr_.IsValid()) {
        v0vr_ = mesh_.NextHalfedge(v1v0_);
        vrv1_ = mesh_.PrevHalfedge(v0vr_);
        vr_   = mesh_.FromVertex(vrv1_);
    }
}
}

/**
 * @brief Collapses admissible edges in order of increasing quadric error.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param nVertices Number of vertices.
 * @param aspectRatio Aspect ratio.
 * @param edgeLength Edge length.
 * @param maxValence Max valence.
 * @param normalDeviation Normal deviation.
 * @param hausdorffError Hausdorff error.
 * @param seamThreshold Seam threshold.
 * @param seamAngleDeviation Seam angle deviation.
 */
void Decimate(
    Mesh&        mesh,
    unsigned int nVertices,
    Scalar       aspectRatio,
    Scalar       edgeLength,
    unsigned int maxValence,
    Scalar       normalDeviation,
    Scalar       hausdorffError,
    Scalar       seamThreshold,
    Scalar       seamAngleDeviation) {
    Decimation decimator(mesh);
    decimator.Initialize(
        aspectRatio,
        edgeLength,
        maxValence,
        normalDeviation,
        hausdorffError,
        seamThreshold,
        seamAngleDeviation);
    decimator.Decimate(nVertices);
}

/**
 * @brief Makes geometric contact a rejection condition before committing an edge collapse.
 * @param mesh Triangulated input whose indices stay stable until compaction.
 * @param vertices Requested number of retained vertices.
 * @param aspect Aspect limit on prospective triangles.
 * @param valence Maximum permitted vertex degree.
 */
void Detail::DecimateEmbedded(Mesh& mesh, unsigned vertices, Scalar aspect, unsigned valence) {
    Decimation decimator(mesh);
    decimator.Initialize(aspect, 0, valence);
    CollapseGuard guard(mesh);
    decimator.Decimate(vertices, &guard);
}

}
