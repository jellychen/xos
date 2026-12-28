/**
 * @file mesh.cc
 * @brief Implements halfedge connectivity, local topology edits and property snapshots.
 */

#include "mesh.h"

#include "algorithms/edge-parameter.h"
#include "algorithms/face-ring.h"
#include "inspector-troubleshoot.h"
#include "algorithms/intersections.h"
#include "doctor/doctor.h"
#include "scoped-recycler.h"

#include <algorithm>
#include <array>
#include <limits>
#include <type_traits>

namespace XOS::TS::Surface {

namespace {

/**
 * @brief Copies user columns without comparing property names on every element.
 * @param properties Property storage for one element domain.
 * @param from Existing source slot.
 * @param to Allocated destination slot.
 * @param builtins Bound mesh columns whose values the topology builder owns.
 */
void CopyCustomProperties(
    PropertyContainer& properties,
    size_t             from,
    size_t             to,
    const auto&... builtins) {
    assert(from < properties.size());
    assert(to < properties.size());
    for (const auto& property : properties.Arrays()) {
        if (((property.get() != &builtins) && ...)) {
            property->Copy(from, to);
        }
    }
}

}

/**
 * @brief Initializes the mesh with its default state.
 */
Mesh::Mesh() {
    vpoint_   = AddVertexProperty<Point>("v:point");
    vconn_    = AddVertexProperty<VertexConnectivity>("v:connectivity");
    hconn_    = AddHalfedgeProperty<HalfedgeConnectivity>("h:connectivity");
    fconn_    = AddFaceProperty<FaceConnectivity>("f:connectivity");
    vdeleted_ = AddVertexProperty<bool>("v:deleted", false);
    edeleted_ = AddEdgeProperty<bool>("e:deleted", false);
    fdeleted_ = AddFaceProperty<bool>("f:deleted", false);
}

/**
 * @brief Releases the resources held by this mesh.
 */
Mesh::~Mesh() = default;

/**
 * @brief Assigns the supplied state to this instance.
 * @param rhs Right operand of the comparison or arithmetic operation.
 * @return Reference to the updated instance.
 */
Mesh& Mesh::operator=(const Mesh& rhs) {
    if (this != &rhs) {
        /*
         * Clone every column descriptor before releasing live handles. Allocation failure
         * leaves the destination mesh and all its properties in their previous state.
         */
        auto vertices  = rhs.vprops_;
        auto halfedges = rhs.hprops_;
        auto edges     = rhs.eprops_;
        auto faces     = rhs.fprops_;
        vprops_        = std::move(vertices);
        hprops_        = std::move(halfedges);
        eprops_        = std::move(edges);
        fprops_        = std::move(faces);
        vpoint_        = EnsureVertexProperty<Point>("v:point");
        vconn_         = EnsureVertexProperty<VertexConnectivity>("v:connectivity");
        hconn_         = EnsureHalfedgeProperty<HalfedgeConnectivity>("h:connectivity");
        fconn_         = EnsureFaceProperty<FaceConnectivity>("f:connectivity");
        vdeleted_      = EnsureVertexProperty<bool>("v:deleted");
        edeleted_      = EnsureEdgeProperty<bool>("e:deleted");
        fdeleted_      = EnsureFaceProperty<bool>("f:deleted");

        deleted_vertices_ = rhs.deleted_vertices_;
        deleted_edges_    = rhs.deleted_edges_;
        deleted_faces_    = rhs.deleted_faces_;
        has_garbage_      = rhs.has_garbage_;
    }

    return *this;
}

/**
 * @brief Creates a mesh snapshot that shares property pages until the first write.
 * @return Shared ownership of the new snapshot.
 */
std::shared_ptr<Mesh> Mesh::MakeSnapshot() const {
    return std::make_shared<Mesh>(*this);
}

/**
 * @brief Rejects a stale editing session even when another edit preserved the element counts.
 * @param snapshot Retained version before the edit.
 * @return True if all six topology columns still share their original directories.
 */
bool Mesh::SharesTopologyWith(const Mesh& snapshot) const noexcept {
    return vconn_.Array().data_.SharesStorageWith(snapshot.vconn_.Array().data_) &&
           hconn_.Array().data_.SharesStorageWith(snapshot.hconn_.Array().data_) &&
           fconn_.Array().data_.SharesStorageWith(snapshot.fconn_.Array().data_) &&
           vdeleted_.Array().data_.SharesStorageWith(snapshot.vdeleted_.Array().data_) &&
           edeleted_.Array().data_.SharesStorageWith(snapshot.edeleted_.Array().data_) &&
           fdeleted_.Array().data_.SharesStorageWith(snapshot.fdeleted_.Array().data_);
}

/**
 * @brief Compares geometric versions independently of custom attributes and read caches.
 * @param snapshot Retained version of the geometry.
 * @return True if no geometry page has detached.
 */
bool Mesh::SharesGeometryWith(const Mesh& snapshot) const noexcept {
    return vpoint_.Array().data_.SharesStorageWith(snapshot.vpoint_.Array().data_) &&
           SharesTopologyWith(snapshot);
}

/**
 * @brief Swaps the position directory without replacing any live property descriptors.
 * @param snapshot Validated fixed-topology version whose coordinates should be restored.
 * @return True if the two versions use the same element handles.
 */
bool Mesh::RestorePositions(const Mesh& snapshot) noexcept {
    if (!SharesTopologyWith(snapshot)) {
        return false;
    }
    vpoint_.Array().data_ = snapshot.vpoint_.Array().data_;
    return true;
}

/**
 * @brief Borrows the current instance without extending its lifetime.
 * @return Non-owning pointer valid for the lifetime of this instance.
 */
uintptr_t Mesh::GetPtr() const {
    return reinterpret_cast<uintptr_t>(this);
}

/**
 * @brief Copies the vertex custom properties.
 * @param from Source element.
 * @param to Destination element.
 */
void Mesh::CopyVertexCustomProperties(Vertex from, Vertex to) {
    CopyCustomProperties(
        vprops_, from.Index(), to.Index(), vpoint_.Array(), vconn_.Array(), vdeleted_.Array());
}

/**
 * @brief Copies the halfedge custom properties.
 * @param from Source element.
 * @param to Destination element.
 */
void Mesh::CopyHalfedgeCustomProperties(Halfedge from, Halfedge to) {
    CopyCustomProperties(hprops_, from.Index(), to.Index(), hconn_.Array());
}

/**
 * @brief Copies the edge custom properties.
 * @param from Source element.
 * @param to Destination element.
 */
void Mesh::CopyEdgeCustomProperties(Edge from, Edge to) {
    CopyCustomProperties(eprops_, from.Index(), to.Index(), edeleted_.Array());
}

/**
 * @brief Copies the face custom properties.
 * @param from Source element.
 * @param to Destination element.
 */
void Mesh::CopyFaceCustomProperties(Face from, Face to) {
    CopyCustomProperties(fprops_, from.Index(), to.Index(), fconn_.Array(), fdeleted_.Array());
}

/**
 * @brief Replaces the stored elements with the supplied contents.
 * @param rhs Source value or right operand.
 * @return Reference to this instance after assignment.
 */
Mesh& Mesh::assign(const Mesh& rhs) {
    if (this != &rhs) {
        /*
         * Clear properties.
         */
        vprops_.clear();
        hprops_.clear();
        eprops_.clear();
        fprops_.clear();

        /*
         * Allocate standard properties.
         */
        vpoint_ = AddVertexProperty<Point>("v:point");
        vconn_  = AddVertexProperty<VertexConnectivity>("v:connectivity");
        hconn_  = AddHalfedgeProperty<HalfedgeConnectivity>("h:connectivity");
        fconn_  = AddFaceProperty<FaceConnectivity>("f:connectivity");

        vdeleted_ = AddVertexProperty<bool>("v:deleted", false);
        edeleted_ = AddEdgeProperty<bool>("e:deleted", false);
        fdeleted_ = AddFaceProperty<bool>("f:deleted", false);

        /*
         * Copy properties from other mesh.
         */
        vpoint_.Array() = rhs.vpoint_.Array();
        vconn_.Array()  = rhs.vconn_.Array();
        hconn_.Array()  = rhs.hconn_.Array();
        fconn_.Array()  = rhs.fconn_.Array();

        vdeleted_.Array() = rhs.vdeleted_.Array();
        edeleted_.Array() = rhs.edeleted_.Array();
        fdeleted_.Array() = rhs.fdeleted_.Array();

        /*
         * Resize (needed by property containers).
         */
        vprops_.resize(rhs.VerticesSize());
        hprops_.resize(rhs.HalfedgesSize());
        eprops_.resize(rhs.EdgesSize());
        fprops_.resize(rhs.FacesSize());

        /*
         * How many elements are deleted?
         */
        deleted_vertices_ = rhs.deleted_vertices_;
        deleted_edges_    = rhs.deleted_edges_;
        deleted_faces_    = rhs.deleted_faces_;
        has_garbage_      = rhs.has_garbage_;
    }

    return *this;
}

/**
 * @brief Removes the stored contents of the mesh.
 */
void Mesh::clear() {
    vprops_.clear();
    hprops_.clear();
    eprops_.clear();
    fprops_.clear();

    FreeMemory();

    vpoint_   = AddVertexProperty<Point>("v:point");
    vconn_    = AddVertexProperty<VertexConnectivity>("v:connectivity");
    hconn_    = AddHalfedgeProperty<HalfedgeConnectivity>("h:connectivity");
    fconn_    = AddFaceProperty<FaceConnectivity>("f:connectivity");
    vdeleted_ = AddVertexProperty<bool>("v:deleted", false);
    edeleted_ = AddEdgeProperty<bool>("e:deleted", false);
    fdeleted_ = AddFaceProperty<bool>("f:deleted", false);

    deleted_vertices_ = 0;
    deleted_edges_    = 0;
    deleted_faces_    = 0;
    has_garbage_      = false;
}

/**
 * @brief Releases unused storage held by the current instance.
 */
void Mesh::FreeMemory() {
    vprops_.FreeMemory();
    hprops_.FreeMemory();
    eprops_.FreeMemory();
    fprops_.FreeMemory();
}

/**
 * @brief Reserves capacity for subsequent insertions.
 * @param nvertices Nvertices.
 * @param nedges Nedges.
 * @param nfaces Nfaces.
 */
void Mesh::reserve(size_t nvertices, size_t nedges, size_t nfaces) {
    vprops_.reserve(nvertices);
    hprops_.reserve(2 * nedges);
    eprops_.reserve(nedges);
    fprops_.reserve(nfaces);
}

/**
 * @brief Reports the properties registered for each mesh element type.
 */
void Mesh::PropertyStats() const {
    std::vector<std::string> props;

    std::cout << "point properties:\n";
    props = VertexProperties();
    for (const auto& prop : props) {
        std::cout << "\t" << prop << std::endl;
    }

    std::cout << "halfedge properties:\n";
    props = HalfedgeProperties();
    for (const auto& prop : props) {
        std::cout << "\t" << prop << std::endl;
    }

    std::cout << "edge properties:\n";
    props = EdgeProperties();
    for (const auto& prop : props) {
        std::cout << "\t" << prop << std::endl;
    }

    std::cout << "face properties:\n";
    props = FaceProperties();
    for (const auto& prop : props) {
        std::cout << "\t" << prop << std::endl;
    }
}

/**
 * @brief Finds the halfedge.
 * @param start Initial position or index.
 * @param end End position or past-the-end index.
 * @return Handle of the requested halfedge.
 */
Halfedge Mesh::FindHalfedge(Vertex start, Vertex end) const {
    assert(IsValid(start) && IsValid(end));
    Halfedge       h  = GetHalfedge(start);
    const Halfedge hh = h;
    if (h.IsValid()) {
        do {
            if (ToVertex(h) == end) {
                return h;
            }
            h = CwRotatedHalfedge(h);
        } while (h != hh);
    }

    return {};
}

/**
 * @brief Finds the edge.
 * @param a Vertex used by the operation.
 * @param b Vertex used by the operation.
 * @return Handle of the requested edge.
 */
Edge Mesh::FindEdge(Vertex a, Vertex b) const {
    Halfedge h = FindHalfedge(a, b);
    return h.IsValid() ? GetEdge(h) : Edge();
}

/**
 * @brief Finds the halfedge point to.
 * @param face Face to process.
 * @param v Vertex handle in the active mesh.
 * @return Handle of the requested halfedge.
 */
Halfedge Mesh::FindHalfedgePointTo(Face face, Vertex v) const {
    for (auto h : Halfedges(face)) {
        if (ToVertex(h) == v) {
            return h;
        }
    }

    return {};
}

/**
 * @brief Adjusts the outgoing halfedge.
 * @param v Vertex handle in the active mesh.
 */
void Mesh::AdjustOutgoingHalfedge(Vertex v) {
    Halfedge       h  = GetHalfedge(v);
    const Halfedge hh = h;
    if (h.IsValid()) {
        do {
            if (IsBoundary(h)) {
                SetHalfedge(v, h);
                return;
            }
            h = CwRotatedHalfedge(h);
        } while (h != hh);
    }
}

/**
 * @brief Appends a vertex at the supplied position.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 * @return Handle of the requested vertex.
 */
Vertex Mesh::AddVertex(Scalar x, Scalar y, Scalar z) {
    return AddVertex(Point(x, y, z));
}

/**
 * @brief Appends a vertex at the supplied position.
 * @param p Point in model coordinates.
 * @return Handle of the requested vertex.
 */
Vertex Mesh::AddVertex(const Point& p) {
    const Point point = p;
    Vertex      v     = NewVertex();
    if (std::isnan(point[0]) || std::isnan(point[1]) || std::isnan(point[2])) {
        vpoint_.Overwrite(v, Point{0, 0, 0});
    } else {
        /*
         * Point equality uses a tolerance; a fresh vertex must retain exact input coordinates.
         */
        vpoint_.Overwrite(v, point);
    }

    return v;
}

/**
 * @brief Appends a vertex at the supplied position.
 * @param vertex Vertex handle in the active mesh.
 * @return Handle of the requested vertex.
 */
Vertex Mesh::AddVertex(const Vertex& vertex) {
    if (!IsValid(vertex)) {
        return {};
    }

    return AddVertex(GetPosition(vertex));
}

/**
 * @brief Adds the loose edge.
 * @param first First element or initial index.
 * @param second Second element or index.
 * @return Handle of the requested halfedge.
 */
Halfedge Mesh::AddLooseEdge(Vertex first, Vertex second) {
    if (!Available(first) || !Available(second) || first == second) {
        return {};
    }

    for (const Vertex vertex : {first, second}) {
        const Halfedge outgoing = GetHalfedge(vertex);
        if (outgoing.IsValid() && !IsBoundary(outgoing)) {
            return {};
        }
    }
    const Halfedge added = NewEdge(first, second);
    for (const Halfedge half : {added, OppositeHalfedge(added)}) {
        const Vertex   vertex   = FromVertex(half);
        const Halfedge incoming = OppositeHalfedge(half);
        const Halfedge boundary = GetHalfedge(vertex);
        if (boundary.IsValid()) {
            SetNextHalfedge(PrevHalfedge(boundary), half);
            SetNextHalfedge(incoming, boundary);
        } else {
            SetNextHalfedge(incoming, half);
            SetHalfedge(vertex, half);
        }
    }

    return added;
}

/**
 * @brief Appends one triangle with the given winding.
 * @param v0 First corner in boundary order.
 * @param v1 Second corner in boundary order.
 * @param v2 Third corner in boundary order.
 * @return Handle of the requested face.
 */
Face Mesh::AddTriangle(Vertex v0, Vertex v1, Vertex v2) {
    add_face_vertices_.resize(3);
    add_face_vertices_[0] = v0;
    add_face_vertices_[1] = v1;
    add_face_vertices_[2] = v2;
    return AddFace(add_face_vertices_);
}

/**
 * @brief Appends one quadrilateral with the given winding.
 * @param v0 First corner in boundary order.
 * @param v1 Second corner in boundary order.
 * @param v2 Third corner in boundary order.
 * @param v3 Fourth corner in boundary order.
 * @return Handle of the requested face.
 */
Face Mesh::AddQuad(Vertex v0, Vertex v1, Vertex v2, Vertex v3) {
    add_face_vertices_.resize(4);
    add_face_vertices_[0] = v0;
    add_face_vertices_[1] = v1;
    add_face_vertices_[2] = v2;
    add_face_vertices_[3] = v3;
    return AddFace(add_face_vertices_);
}

/**
 * @brief Appends a polygon with the supplied corner order.
 * @param vertices Vertex data in traversal order.
 * @return Handle of the requested face.
 */
Face Mesh::AddFace(const std::vector<Vertex>& vertices) {
    const size_t n(vertices.size());
    assert(n > 2);

    Vertex   v;
    size_t   i, ii, id;
    Halfedge innerNext, innerPrev, outerNext, outerPrev, boundaryNext, boundaryPrev, patchStart,
        patchEnd;

    /*
     * Use global arrays to avoid new/delete of local arrays.
     */
    std::vector<Halfedge>& halfedges   = add_face_halfedges_;
    std::vector<bool>&     isNew       = add_face_is_new_;
    std::vector<bool>&     needsAdjust = add_face_needs_adjust_;
    NextCache&             nextCache   = add_face_next_cache_;
    halfedges.clear();
    halfedges.resize(n);
    isNew.clear();
    isNew.resize(n);
    needsAdjust.clear();
    needsAdjust.resize(n, false);
    nextCache.clear();
    nextCache.reserve(3 * n);

    /*
     * Test for topological errors.
     */
    for (i = 0, ii = 1; i < n; ++i, ++ii, ii %= n) {
        if (!IsBoundary(vertices[i])) {
            auto what = "Mesh::add_face: Complex vertex.";
            throw TopologyException(what);
        }

        halfedges[i] = FindHalfedge(vertices[i], vertices[ii]);
        isNew[i]     = !halfedges[i].IsValid();

        if (!isNew[i] && !IsBoundary(halfedges[i])) {
            auto what = "Mesh::add_face: Complex edge.";
            throw TopologyException(what);
        }
    }

    /*
     * Re-link patches if necessary.
     */
    for (i = 0, ii = 1; i < n; ++i, ++ii, ii %= n) {
        if (!isNew[i] && !isNew[ii]) {
            innerPrev = halfedges[i];
            innerNext = halfedges[ii];

            if (NextHalfedge(innerPrev) != innerNext) {
                /*
                 * Here comes the ugly part... we have to relink a whole patch.
                 */

                /*
                 * Search a free gap free gap will be between boundaryPrev and boundaryNext.
                 */
                outerPrev    = OppositeHalfedge(innerNext);
                outerNext    = OppositeHalfedge(innerPrev);
                boundaryPrev = outerPrev;
                do {
                    boundaryPrev = OppositeHalfedge(NextHalfedge(boundaryPrev));
                } while (!IsBoundary(boundaryPrev) || boundaryPrev == innerPrev);
                boundaryNext = NextHalfedge(boundaryPrev);
                assert(IsBoundary(boundaryPrev));
                assert(IsBoundary(boundaryNext));

                /*
                 * Ok ?
                 */
                if (boundaryNext == innerNext) {
                    auto what = "Mesh::add_face: Patch re-linking failed.";
                    throw TopologyException(what);
                }

                /*
                 * Other halfedges' handles.
                 */
                patchStart = NextHalfedge(innerPrev);
                patchEnd   = PrevHalfedge(innerNext);

                /*
                 * Relink.
                 */
                nextCache.emplace_back(boundaryPrev, patchStart);
                nextCache.emplace_back(patchEnd, boundaryNext);
                nextCache.emplace_back(innerPrev, innerNext);
            }
        }
    }

    /*
     * Create missing edges.
     */
    for (i = 0, ii = 1; i < n; ++i, ++ii, ii %= n) {
        if (isNew[i]) {
            halfedges[i] = NewEdge(vertices[i], vertices[ii]);
        }
    }

    /*
     * Create the face.
     */
    Face f(NewFace());
    SetHalfedge(f, halfedges[n - 1]);

    /*
     * Setup halfedges.
     */
    for (i = 0, ii = 1; i < n; ++i, ++ii, ii %= n) {
        v         = vertices[ii];
        innerPrev = halfedges[i];
        innerNext = halfedges[ii];

        id = 0;
        if (isNew[i]) {
            id |= 1;
        }

        if (isNew[ii]) {
            id |= 2;
        }

        if (id) {
            outerPrev = OppositeHalfedge(innerNext);
            outerNext = OppositeHalfedge(innerPrev);

            /*
             * Set outer links.
             */
            switch (id) {
            case 1:
                boundaryPrev = PrevHalfedge(innerNext);
                nextCache.emplace_back(boundaryPrev, outerNext);
                SetHalfedge(v, outerNext);
                break;

            case 2:
                boundaryNext = NextHalfedge(innerPrev);
                nextCache.emplace_back(outerPrev, boundaryNext);
                SetHalfedge(v, boundaryNext);
                break;

            case 3:
                if (!GetHalfedge(v).IsValid()) {
                    SetHalfedge(v, outerNext);
                    nextCache.emplace_back(outerPrev, outerNext);
                } else {
                    boundaryNext = GetHalfedge(v);
                    boundaryPrev = PrevHalfedge(boundaryNext);
                    nextCache.emplace_back(boundaryPrev, outerNext);
                    nextCache.emplace_back(outerPrev, boundaryNext);
                }
                break;
            }

            /*
             * Set inner link.
             */
            nextCache.emplace_back(innerPrev, innerNext);
        } else {
            needsAdjust[ii] = (GetHalfedge(v) == innerNext);
        }

        /*
         * Set face handle.
         */
        SetFace(halfedges[i], f);
    }

    /*
     * Process next halfedge cache.
     */
    NextCache::const_iterator ncIt(nextCache.begin()), ncEnd(nextCache.end());
    for (; ncIt != ncEnd; ++ncIt) {
        SetNextHalfedge(ncIt->first, ncIt->second);
    }

    /*
     * Adjust vertices' halfedge handle.
     */
    for (i = 0; i < n; ++i) {
        if (needsAdjust[i]) {
            AdjustOutgoingHalfedge(vertices[i]);
        }
    }

    return f;
}

/**
 * @brief Counts the edges incident to the supplied mesh element.
 * @param v Vertex handle in the active mesh.
 * @return Number of incident edges or face corners.
 */
size_t Mesh::Valence(Vertex v) const {
    auto vv = Vertices(v);
    return std::distance(vv.begin(), vv.end());
}

/**
 * @brief Counts the edges incident to the supplied mesh element.
 * @param f Face handle in the active mesh.
 * @return Number of incident edges or face corners.
 */
size_t Mesh::Valence(Face f) const {
    auto vv = Vertices(f);
    return std::distance(vv.begin(), vv.end());
}

/**
 * @brief Tests whether the geometry is degenerate.
 * @param f Face handle in the active mesh.
 * @return True when the mesh is morbid.
 */
bool Mesh::IsMorbid(Face f) const {
    if (!IsValid(f) || IsDeleted(f)) {
        return false;
    }

    return Valence(f) < 3;
}

/**
 * @brief Tests whether the geometry is degenerate.
 * @param h Halfedge handle in the active mesh.
 * @return True when the mesh is morbid.
 */
bool Mesh::IsMorbid(Halfedge h) const {
    if (!IsValid(h) || IsDeleted(h)) {
        return false;
    }

    return IsMorbid(GetFace(h));
}

/**
 * @brief Tests whether the geometry is degenerate.
 * @param a Edge used by the operation.
 * @param b Edge used by the operation.
 * @return True when the mesh is morbid.
 */
bool Mesh::IsMorbid(Edge a, Edge b) const {
    if (!IsValid(a) || IsDeleted(a) || !IsValid(b) || IsDeleted(b)) {
        return false;
    }

    if (a == b) {
        return false;
    }

    if (!IsMorbid(a) || !IsMorbid(b)) {
        return false;
    }

    auto af0 = GetFace(GetHalfedge(a, 0));
    auto af1 = GetFace(GetHalfedge(a, 1));
    auto bf0 = GetFace(GetHalfedge(b, 0));
    auto bf1 = GetFace(GetHalfedge(b, 1));
    return (af0.IsValid() && (af0 == bf0 || af0 == bf1)) ||
           (af1.IsValid() && (af1 == bf0 || af1 == bf1));
}

/**
 * @brief Tests whether the geometry is degenerate.
 * @param e Edge handle in the active mesh.
 * @return True when the mesh is morbid.
 */
bool Mesh::IsMorbid(Edge e) const {
    if (!IsValid(e) || IsDeleted(e)) {
        return false;
    }

    return IsMorbid(GetHalfedge(e, 0)) || IsMorbid(GetHalfedge(e, 1));
}

/**
 * @brief Finds the incident halfedge ending at the specified vertex.
 * @param vertex Vertex handle in the active mesh.
 * @return Halfedge point to.
 */
Halfedge Mesh::HalfedgePointTo(Vertex vertex) const {
    if (!IsValid(vertex) || IsDeleted(vertex)) {
        return {};
    }
    auto h = GetHalfedge(vertex);
    if (!h.IsValid()) {
        return {};
    }

    return OppositeHalfedge(h);
}

/**
 * @brief Finds the incident halfedge ending at the specified vertex.
 * @param h Halfedge handle in the active mesh.
 * @param vertex Vertex handle in the active mesh.
 * @return Halfedge point to.
 */
Halfedge Mesh::HalfedgePointTo(Halfedge h, Vertex vertex) const {
    if (!IsValid(h) || IsDeleted(h)) {
        return {};
    }

    if (!IsValid(vertex) || IsDeleted(vertex)) {
        return {};
    }

    auto current = h;
    while (true) {
        if (ToVertex(current) == vertex) {
            return current;
        }
        current = NextHalfedge(current);
        if (h == current) {
            return {};
        }
    }

    return {};
}

/**
 * @brief Tests whether the mesh is vertex on face.
 * @param face Face to process.
 * @param vertex Vertex handle in the active mesh.
 * @return True when the mesh is vertex on face.
 */
bool Mesh::IsVertexOnFace(Face face, Vertex vertex) const {
    if (!IsValid(face) || IsDeleted(face)) {
        return false;
    }

    if (!IsValid(vertex) || IsDeleted(vertex)) {
        return false;
    }

    auto h       = GetHalfedge(face);
    auto current = h;
    while (true) {
        if (ToVertex(current) == vertex) {
            return true;
        }
        current = NextHalfedge(current);
        if (current == h) {
            break;
        }
    }

    return false;
}

/**
 * @brief Tests whether the mesh is edge on face.
 * @param face Face to process.
 * @param e Edge handle in the active mesh.
 * @return True when the mesh is edge on face.
 */
bool Mesh::IsEdgeOnFace(Face face, Edge e) const {
    if (!IsValid(face) || IsDeleted(face)) {
        return false;
    }

    if (!IsValid(e) || IsDeleted(e)) {
        return false;
    }

    auto h0 = GetHalfedge(e, 0);
    if (GetFace(h0) == face) {
        return true;
    }

    auto h1 = GetHalfedge(e, 1);
    if (GetFace(h1) == face) {
        return true;
    }

    return false;
}

/**
 * @brief Tests whether the mesh is on same face.
 * @param h0 First directed halfedge.
 * @param h1 Second directed halfedge.
 * @return True when the mesh is on same face.
 */
bool Mesh::IsOnSameFace(Halfedge h0, Halfedge h1) const {
    if (!IsValid(h0) || IsDeleted(h0) || IsBoundary(h0)) {
        return false;
    }

    if (!IsValid(h1) || IsDeleted(h1) || IsBoundary(h1)) {
        return false;
    }

    if (h0 == h1) {
        return true;
    }

    auto current = h0;
    while (true) {
        if (current == h1) {
            return true;
        }

        current = NextHalfedge(current);
        if (current == h0) {
            break;
        }
    }

    return false;
}

/**
 * @brief Tests whether the mesh is on same face.
 * @param e0 Edge used for this operation.
 * @param e1 Edge used for this operation.
 * @return True when the mesh is on same face.
 */
bool Mesh::IsOnSameFace(Edge e0, Edge e1) const {
    if (!IsValid(e0) || IsDeleted(e0)) {
        return false;
    }

    if (!IsValid(e1) || IsDeleted(e1)) {
        return false;
    }

    auto e0h0 = GetHalfedge(e0, 0);
    auto e0h1 = GetHalfedge(e0, 1);
    auto e1h0 = GetHalfedge(e1, 0);
    auto e1h1 = GetHalfedge(e1, 1);

    return IsOnSameFace(e0h0, e1h0) || IsOnSameFace(e0h0, e1h1) || IsOnSameFace(e0h1, e1h0) ||
           IsOnSameFace(e0h1, e1h1);
}

/**
 * @brief Finds the halfedge point to vertex.
 * @param face Face to process.
 * @param vertex Vertex handle in the active mesh.
 * @return Handle of the requested halfedge.
 */
Halfedge Mesh::FindHalfedgePointToVertex(Face face, Vertex vertex) const {
    if (!IsValid(face) || IsDeleted(face)) {
        return {};
    }

    if (!IsValid(vertex) || IsDeleted(vertex)) {
        return {};
    }

    auto h       = GetHalfedge(face);
    auto current = h;
    while (true) {
        if (ToVertex(current) == vertex) {
            return current;
        }

        current = NextHalfedge(current);
        if (current == h) {
            break;
        }
    }

    return {};
}

/**
 * @brief Computes the combined dir vector result for halfedge connectivity.
 * @param h Halfedge handle in the active mesh.
 * @return Combined dir vector.
 * @throws std::invalid_argument Halfedge is invalidate.
 */
DIR Mesh::CombinedDirVector(Halfedge h) const {
    if (!IsValid(h) || IsDeleted(h)) {
        throw std::invalid_argument("halfedge is invalidate");
    }
    auto last = GetPosition(ToVertex(OppositeHalfedge(h)));
    auto p    = GetPosition(ToVertex(h));
    auto next = GetPosition(ToVertex(NextHalfedge(h)));
    auto v0   = last - p;
    auto v1   = next - p;
    auto vc   = v0 + v1;
    return Normal(vc[0], vc[1], vc[2]);
}

/**
 * @brief Computes the midpoint of the directed edge.
 * @param h Halfedge handle in the active mesh.
 * @return Halfedge center position.
 * @throws std::invalid_argument Halfedge is invalidate.
 */
Point Mesh::HalfedgeCenterPosition(Halfedge h) const {
    if (!IsValid(h) || IsDeleted(h)) {
        throw std::invalid_argument("halfedge is invalidate");
    }

    return 0.5f * (GetPosition(ToVertex(h)) + GetPosition(FromVertex(h)));
}

/**
 * @brief Performs the vertex adjust outgoing halfedge step for halfedge connectivity.
 * @param v Vertex handle in the active mesh.
 */
void Mesh::VertexAdjustOutgoingHalfedge(Vertex v) {
    AdjustOutgoingHalfedge(v);
}

/**
 * @brief Adjusts the outgoing halfedges.
 */
void Mesh::AdjustOutgoingHalfedges() {
    std::vector<bool> reachable;
    reachable.resize(VerticesSize(), false);

    for (auto f : Faces()) {
        for (auto h : Halfedges(f)) {
            auto v = FromVertex(h);
            SetHalfedge(v, h);
            VertexAdjustOutgoingHalfedge(v);
            reachable[ToVertex(h).Index()] = true;
        }
    }

    for (auto v : Vertices()) {
        if (!reachable[v.Index()]) {
            SetHalfedge(v, Halfedge());
        }
    }
}

/**
 * @brief Computes the direction from the source to the target vertex.
 * @param h Halfedge handle in the active mesh.
 * @return Halfedge dir.
 */
DIR Mesh::HalfedgeDir(Halfedge h) const {
    assert(IsValid(h) && !IsDeleted(h));
    return GetPosition(ToVertex(h)) - GetPosition(FromVertex(h));
}

/**
 * @brief Tests whether the mesh is triangle mesh.
 * @return True if every face has three corners.
 */
bool Mesh::IsTriangleMesh() const {
    for (auto f : Faces()) {
        if (Valence(f) != 3) {
            return false;
        }
    }

    return true;
}

/**
 * @brief Tests whether the mesh is quad mesh.
 * @return True if every face has four corners.
 */
bool Mesh::IsQuadMesh() const {
    for (auto f : Faces()) {
        if (Valence(f) != 4) {
            return false;
        }
    }

    return true;
}

/**
 * @brief Replaces the vertex.
 * @param v0 First vertex.
 * @param v1 Second vertex.
 * @return True if the requested operation succeeds.
 * @throws std::runtime_error ToVertex(opposite) != v0.
 */
bool Mesh::ReplaceVertex(Vertex v0, Vertex v1) {
    if (!IsValid(v0) || IsDeleted(v0)) {
        return false;
    }

    if (!IsValid(v1) || IsDeleted(v1)) {
        return false;
    }

    if (v0 == v1) {
        return false;
    }

    SetPosition(v1, GetPosition(v0));
    SetHalfedge(v1, GetHalfedge(v0));

    Halfedge hStart = GetHalfedge(v0);
    if (!IsValid(hStart) || IsDeleted(hStart)) {
        return false;
    }

    Halfedge h = hStart;
    while (true) {
        Halfedge opposite = OppositeHalfedge(h);
        if (ToVertex(opposite) != v0) {
            throw std::runtime_error("ToVertex(opposite) != v0");
        }
        SetVertex(opposite, v1);

        Halfedge next = NextHalfedge(opposite);
        if (next == hStart) {
            break;
        }
        h = next;
    }

    SetHalfedge(v0, Halfedge());

    return true;
}

/**
 * @brief Divides the geometry at the specified location.
 * @param f Face handle in the active mesh.
 * @param v Vertex handle in the active mesh.
 */
void Mesh::Split(Face f, Vertex v) {
    Halfedge hend = GetHalfedge(f);
    Halfedge h    = NextHalfedge(hend);
    Halfedge hold = NewEdge(ToVertex(hend), v);
    SetNextHalfedge(hend, hold);
    SetFace(hold, f);
    hold = OppositeHalfedge(hold);
    while (h != hend) {
        Halfedge hnext = NextHalfedge(h);
        Face     fnew  = NewFace();
        SetHalfedge(fnew, h);
        Halfedge hnew = NewEdge(ToVertex(h), v);
        SetNextHalfedge(hnew, hold);
        SetNextHalfedge(hold, h);
        SetNextHalfedge(h, hnew);
        SetFace(hnew, fnew);
        SetFace(hold, fnew);
        SetFace(h, fnew);
        hold = OppositeHalfedge(hnew);
        h    = hnext;
    }
    SetNextHalfedge(hold, hend);
    SetNextHalfedge(NextHalfedge(hend), hold);
    SetFace(hold, f);
    SetHalfedge(v, hold);
}

/**
 * @brief Divides the geometry at the specified location.
 * @param e Edge handle in the active mesh.
 * @param v Vertex handle in the active mesh.
 * @return Split.
 */
Halfedge Mesh::Split(Edge e, Vertex v) {
    Halfedge h0 = GetHalfedge(e, 0);
    Halfedge o0 = GetHalfedge(e, 1);
    Vertex   v2 = ToVertex(o0);
    Halfedge e1 = NewEdge(v, v2);
    Halfedge t1 = OppositeHalfedge(e1);
    Face     f0 = GetFace(h0);
    Face     f3 = GetFace(o0);
    SetHalfedge(v, h0);
    SetVertex(o0, v);

    if (!IsBoundary(h0)) {
        Halfedge h1 = NextHalfedge(h0);
        Halfedge h2 = NextHalfedge(h1);
        Vertex   v1 = ToVertex(h1);
        Halfedge e0 = NewEdge(v, v1);
        Halfedge t0 = OppositeHalfedge(e0);
        Face     f1 = NewFace();
        SetHalfedge(f0, h0);
        SetHalfedge(f1, h2);
        SetFace(h1, f0);
        SetFace(t0, f0);
        SetFace(h0, f0);
        SetFace(h2, f1);
        SetFace(t1, f1);
        SetFace(e0, f1);
        SetNextHalfedge(h0, h1);
        SetNextHalfedge(h1, t0);
        SetNextHalfedge(t0, h0);
        SetNextHalfedge(e0, h2);
        SetNextHalfedge(h2, t1);
        SetNextHalfedge(t1, e0);
    } else {
        SetNextHalfedge(PrevHalfedge(h0), t1);
        SetNextHalfedge(t1, h0);
    }

    if (!IsBoundary(o0)) {
        Halfedge o1 = NextHalfedge(o0);
        Halfedge o2 = NextHalfedge(o1);
        Vertex   v3 = ToVertex(o1);
        Halfedge e2 = NewEdge(v, v3);
        Halfedge t2 = OppositeHalfedge(e2);
        Face     f2 = NewFace();
        SetHalfedge(f2, o1);
        SetHalfedge(f3, o0);
        SetFace(o1, f2);
        SetFace(t2, f2);
        SetFace(e1, f2);
        SetFace(o2, f3);
        SetFace(o0, f3);
        SetFace(e2, f3);
        SetNextHalfedge(e1, o1);
        SetNextHalfedge(o1, t2);
        SetNextHalfedge(t2, e1);
        SetNextHalfedge(o0, e2);
        SetNextHalfedge(e2, o2);
        SetNextHalfedge(o2, o0);
    } else {
        SetNextHalfedge(e1, NextHalfedge(o0));
        SetNextHalfedge(o0, e1);
        SetHalfedge(v, e1);
    }

    if (GetHalfedge(v2) == h0) {
        SetHalfedge(v2, t1);
    }

    return t1;
}

/**
 * @brief Inserts the vertex.
 * @param h0 First directed halfedge.
 * @param v Vertex handle in the active mesh.
 * @return Insert vertex.
 */
Halfedge Mesh::InsertVertex(Halfedge h0, Vertex v) {
    SplitChannels channels(*this);
    const auto    t = Detail::EdgeParameter(
        ToGLM(FromVertexPosition(h0)), ToGLM(ToVertexPosition(h0)), ToGLM(GetPosition(v)));
    return SplitSide(h0, v, channels, t);
}

/**
 * @brief Resolves optional attribute handles once while the property schema is stable.
 * @param mesh Mesh whose existing columns will be updated.
 */
Mesh::SplitChannels::SplitChannels(const Mesh& mesh)
    : uv_(mesh.GetVertexProperty<glm::vec2>("v:topo:uv")),
      color_(mesh.GetVertexProperty<glm::vec3>("v:topo:color")),
      corner_(mesh.GetHalfedgeProperty<glm::vec2>("h:topo:uv")),
      sources_(mesh.GetVertexProperty<Base::VertexStencil>(Base::kVertexStencil)) {
}

/**
 * @brief Splits one edge and preserves both directed corner sequences.
 * @param h0 Original directed edge.
 * @param v Isolated vertex at the split position.
 * @param channels Attribute descriptors from the same mesh.
 * @param t Fraction along the old edge.
 * @return Opposite side of the new edge.
 */
Halfedge Mesh::SplitSide(Halfedge h0, Vertex v, SplitChannels& channels, double t) {
    const auto v0                                    = FromVertex(h0);
    const auto previous                              = PrevHalfedge(h0);
    const auto h2                                    = NextHalfedge(h0);
    const auto o0                                    = OppositeHalfedge(h0);
    const auto o2                                    = PrevHalfedge(o0);
    const auto v2                                    = ToVertex(h0);
    const auto fh                                    = GetFace(h0);
    const auto fo                                    = GetFace(o0);
    auto& [vertexUv, vertexColor, cornerUv, sources] = channels;
    const glm::vec2 uvH =
        cornerUv && fh.IsValid()
            ? glm::vec2(glm::mix(glm::dvec2(cornerUv[previous]), glm::dvec2(cornerUv[h0]), t))
            : glm::vec2(0.0F);
    const glm::vec2 uvO =
        cornerUv && fo.IsValid()
            ? glm::vec2(glm::mix(glm::dvec2(cornerUv[o0]), glm::dvec2(cornerUv[o2]), t))
            : glm::vec2(0.0F);

    /*
     * Shortcut: Unknown property types inherit the nearest endpoint; add channel-specific
     * interpolation when a new authored continuous attribute is introduced.
     */
    CopyVertexCustomProperties(t <= 0.5 ? v0 : v2, v);
    if (sources) {
        const std::array<Base::VertexStencil, 2> endpoints{sources[v0], sources[v2]};
        sources.Set(v, Base::VertexStencil::Blend(endpoints, std::array{1 - t, t}));
    }
    if (vertexUv) {
        vertexUv.Set(v, glm::vec2(glm::mix(glm::dvec2(vertexUv[v0]), glm::dvec2(vertexUv[v2]), t)));
    }
    if (vertexColor) {
        vertexColor.Set(
            v, glm::vec3(glm::mix(glm::dvec3(vertexColor[v0]), glm::dvec3(vertexColor[v2]), t)));
    }
    Halfedge h1 = NewEdge();
    Halfedge o1 = OppositeHalfedge(h1);
    CopyEdgeCustomProperties(GetEdge(h0), GetEdge(h1));
    CopyHalfedgeCustomProperties(h0, h1);
    CopyHalfedgeCustomProperties(fo.IsValid() && t > 0.5 ? o2 : o0, o1);
    if (fh.IsValid() && t <= 0.5) {
        CopyHalfedgeCustomProperties(previous, h0);
    }
    if (cornerUv && fh.IsValid()) {
        cornerUv.Set(h0, uvH);
    }
    if (cornerUv && fo.IsValid()) {
        cornerUv.Set(o1, uvO);
    }

    /*
     * Write each new record once. Existing records retain their unchanged fields.
     * A boundary endpoint keeps its outgoing boundary side unless that side split.
     */
    const bool keepBoundary = fo.IsValid() && IsBoundary(v2);
    hconn_.Overwrite(h1, {fh, v2, h2, h0});
    hconn_.Overwrite(o1, {fo, v, o0, o2});
    hconn_(h2).prev_halfedge_ = h1;
    auto& first               = hconn_(h0);
    first.next_halfedge_      = h1;
    first.vertex_             = v;
    hconn_(o0).prev_halfedge_ = o1;
    hconn_(o2).next_halfedge_ = o1;
    if (!keepBoundary) {
        SetHalfedge(v2, o1);
    }
    SetHalfedge(v, fh.IsValid() && !fo.IsValid() ? o0 : h1);
    if (fh.IsValid()) {
        SetHalfedge(fh, h0);
    }

    if (fo.IsValid()) {
        SetHalfedge(fo, o1);
    }

    return o1;
}

/**
 * @brief Inserts the edge.
 * @param h0 First directed halfedge.
 * @param h1 Second directed halfedge.
 * @return Insert edge.
 * @throws std::runtime_error H0 and h1 is adjoin.
 */
Halfedge Mesh::InsertEdge(Halfedge h0, Halfedge h1) {
    assert(GetFace(h0) == GetFace(h1));
    assert(GetFace(h0).IsValid());

    if (NextHalfedge(h0) == h1 || (NextHalfedge(h1) == h0)) {
        throw std::runtime_error("h0 and h1 is adjoin");
    }

    Vertex   v0 = ToVertex(h0);
    Vertex   v1 = ToVertex(h1);
    Halfedge h2 = NextHalfedge(h0);
    Halfedge h3 = NextHalfedge(h1);
    Halfedge h4 = NewEdge();
    Halfedge h5 = OppositeHalfedge(h4);

    Face f0 = GetFace(h0);
    Face f1 = NewFace();
    CopyFaceCustomProperties(f0, f1);
    CopyHalfedgeCustomProperties(h1, h4);
    CopyHalfedgeCustomProperties(h0, h5);

    SetHalfedge(f0, h0);
    SetHalfedge(f1, h1);
    /*
     * The new chord closes both loops. Walk only the original sides transferred to f1.
     */
    hconn_.Overwrite(h4, {f0, v1, h3, h0});
    hconn_.Overwrite(h5, {f1, v0, h2, h1});
    hconn_(h0).next_halfedge_ = h4;
    hconn_(h3).prev_halfedge_ = h4;
    hconn_(h1).next_halfedge_ = h5;
    hconn_(h2).prev_halfedge_ = h5;
    for (auto h = h2; h != h5;) {
        auto& link = hconn_(h);
        link.face_ = f1;
        h          = link.next_halfedge_;
    }

    return h4;
}

/**
 * @brief Inserts the edge.
 * @param face Face to process.
 * @param v0 First vertex.
 * @param v1 Second vertex.
 * @return Insert edge.
 */
Halfedge Mesh::InsertEdge(Face face, Vertex v0, Vertex v1) {
    Halfedge h0, h1;
    for (auto h : Halfedges(face)) {
        if (IsValid(h0) && IsValid(h1)) {
            break;
        }

        if (ToVertex(h) == v0) {
            h0 = h;
            continue;
        }

        if (ToVertex(h) == v1) {
            h1 = h;
            continue;
        }
    }

    if (!IsValid(h0) || !IsValid(h1)) {
        return {};
    }

    if (NextHalfedge(h0) == h1) {
        return h1;
    } else if (NextHalfedge(h1) == h0) {
        return OppositeHalfedge(h0);
    }

    return InsertEdge(h0, h1);
}

namespace {

/**
 * @brief Promotes coordinates before subtraction to avoid rounding the predicate in float.
 * @param mesh Mesh supplying the position.
 * @param vertex Live vertex on the candidate patch.
 * @return Position used for local area tests.
 */
glm::dvec3 Coordinates(const Mesh& mesh, Vertex vertex) {
    const auto& p = mesh.GetPosition(vertex);
    return {p[0], p[1], p[2]};
}

/**
 * @brief Tests the length of one face or boundary cycle without walking the whole ring.
 * @param mesh Mesh supplying connectivity.
 * @param side First halfedge in the cycle.
 * @return True for a three-edge cycle.
 */
bool HasThreeSides(const Mesh& mesh, Halfedge side) {
    return mesh.NextHalfedge(mesh.NextHalfedge(side)) == mesh.PrevHalfedge(side);
}

/**
 * @brief Rejects a reversed face or one with negligible projected area at the input precision.
 * @param original Oriented area vector before the edit.
 * @param result Proposed oriented area vector in the same coordinate system.
 * @return True if the orientation survives and the area is significant at this scale.
 */
bool PreservesArea(const glm::dvec3& original, const glm::dvec3& result) {
    constexpr double kTolerance = 4.0 * std::numeric_limits<Scalar>::epsilon();
    return glm::dot(original, result) > kTolerance * glm::dot(original, original);
}

/**
 * @brief Checks a surviving polygon after replacing the origin of one outgoing halfedge.
 * @param mesh Unmodified input patch.
 * @param side Outgoing side at the vertex to remove.
 * @param target Vertex to retain.
 * @return False for a degenerate polygon or a reversed winding.
 */
bool PreservesCorner(const Mesh& mesh, Halfedge side, Vertex target) {
    const auto next     = mesh.ToVertex(side);
    const auto previous = mesh.FromVertex(mesh.PrevHalfedge(side));
    const auto origin   = Coordinates(mesh, next);
    const auto edge     = Coordinates(mesh, previous) - origin;
    const auto before   = Coordinates(mesh, mesh.FromVertex(side)) - origin;
    const auto after    = Coordinates(mesh, target) - origin;

    /*
     * The next corner is the local origin. Only the last cross product changes.
     * Triangles have no other terms, even on a folded or curved patch.
     */
    glm::dvec3 rest(0);
    if (!HasThreeSides(mesh, side)) {
        const auto end = mesh.PrevHalfedge(side);
        glm::dvec3 last(0);
        for (auto h = mesh.NextHalfedge(side); h != end; h = mesh.NextHalfedge(h)) {
            const auto vertex  = mesh.ToVertex(h);
            const auto current = Coordinates(mesh, vertex) - origin;
            rest += glm::cross(last, current);
            last = current;
        }
    }

    return PreservesArea(rest + glm::cross(edge, before), rest + glm::cross(edge, after));
}

}

/**
 * @brief Checks both replacement triangles before permitting a diagonal exchange.
 * @param e Candidate diagonal between distinct triangular faces.
 * @return False for a missing edge, a duplicate diagonal or a folded or collapsed patch.
 */
bool Mesh::IsFlipOk(Edge e) const {
    if (!Available(e) || IsBoundary(e)) {
        return false;
    }

    const auto h0 = GetHalfedge(e, 0);
    const auto h1 = GetHalfedge(e, 1);
    if (GetFace(h0) == GetFace(h1) || !HasThreeSides(*this, h0) || !HasThreeSides(*this, h1)) {
        return false;
    }

    const auto v0 = ToVertex(NextHalfedge(h0));
    const auto v1 = ToVertex(NextHalfedge(h1));
    if (v0 == v1 || FindHalfedge(v0, v1).IsValid()) {
        return false;
    }

    /*
     * Both new faces must have positive signed area in the original patch plane.
     * The sum of their normals is independent of the chosen diagonal.
     */
    const auto a      = Coordinates(*this, FromVertex(h0));
    const auto b      = Coordinates(*this, ToVertex(h0));
    const auto c      = Coordinates(*this, v0);
    const auto d      = Coordinates(*this, v1);
    const auto normal = glm::cross(b - a, c - d);
    return PreservesArea(normal, glm::cross(c - d, a - d)) &&
           PreservesArea(normal, glm::cross(d - c, b - c));
}

/**
 * @brief Exchanges a valid triangular diagonal without modifying an inadmissible patch.
 * @param e Edge handle in the active mesh.
 */
void Mesh::Flip(Edge e) {
    if (!IsFlipOk(e)) {
        return;
    }

    Halfedge a0  = GetHalfedge(e, 0);
    Halfedge b0  = GetHalfedge(e, 1);
    Halfedge a1  = NextHalfedge(a0);
    Halfedge a2  = NextHalfedge(a1);
    Halfedge b1  = NextHalfedge(b0);
    Halfedge b2  = NextHalfedge(b1);
    Vertex   va0 = ToVertex(a0);
    Vertex   va1 = ToVertex(a1);
    Vertex   vb0 = ToVertex(b0);
    Vertex   vb1 = ToVertex(b1);
    Face     fa  = GetFace(a0);
    Face     fb  = GetFace(b0);

    SetVertex(a0, va1);
    SetVertex(b0, vb1);
    SetNextHalfedge(a0, a2);
    SetNextHalfedge(a2, b1);
    SetNextHalfedge(b1, a0);
    SetNextHalfedge(b0, b2);
    SetNextHalfedge(b2, a1);
    SetNextHalfedge(a1, b0);
    SetFace(a1, fb);
    SetFace(b1, fa);
    SetHalfedge(fa, a0);
    SetHalfedge(fb, b0);

    if (GetHalfedge(va0) == b0) {
        SetHalfedge(va0, a1);
    }

    if (GetHalfedge(vb0) == a0) {
        SetHalfedge(vb0, b1);
    }
}

/**
 * @brief Tests the local link condition and the orientation of every surviving face.
 * @param v0v1 Directed edge from the vertex to remove to the vertex to retain.
 * @return True if the contraction preserves the local surface and boundary cycles.
 */
bool Mesh::IsCollapseOk(Halfedge v0v1) const {
    if (!CanContractLink(v0v1)) {
        return false;
    }
    const auto v1v0   = OppositeHalfedge(v0v1);
    const auto target = ToVertex(v0v1);
    for (const auto side : Halfedges(FromVertex(v0v1))) {
        if (!IsBoundary(side) &&
            !((side == v0v1 || PrevHalfedge(side) == v1v0) && HasThreeSides(*this, side)) &&
            !PreservesCorner(*this, side, target)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Excludes duplicate links, pinched rims and repeated corners in surviving faces.
 * @param v0v1 Directed edge from the removed vertex to the retained vertex.
 * @return True for an admissible contraction of this local patch.
 */
bool Mesh::CanContractLink(Halfedge v0v1) const {
    if (!Available(v0v1)) {
        return false;
    }

    const auto v1v0 = OppositeHalfedge(v0v1);
    const auto v0   = FromVertex(v0v1);
    const auto v1   = ToVertex(v0v1);
    if (v0 == v1 || GetFace(v0v1) == GetFace(v1v0) ||
        (IsBoundary(v0) && IsBoundary(v1) && !IsBoundary(GetEdge(v0v1)))) {
        return false;
    }

    /*
     * Only a vanishing triangle permits an extra common neighbor. A polygonal
     * side survives the contraction and must retain its own distinct edges.
     */
    Vertex left, right;
    for (const auto side : {v0v1, v1v0}) {
        if (!HasThreeSides(*this, side)) {
            continue;
        }
        if (IsBoundary(side) || (IsBoundary(OppositeHalfedge(NextHalfedge(side))) &&
                                 IsBoundary(OppositeHalfedge(PrevHalfedge(side))))) {
            return false;
        }
        (side == v0v1 ? left : right) = ToVertex(NextHalfedge(side));
    }
    if (left.IsValid() && left == right) {
        return false;
    }

    /*
     * Contracting a tetrahedron would leave coincident triangles with reversed winding.
     * This is the shared-edge part of the link condition for a simplicial surface.
     */
    if (left.IsValid() && right.IsValid() && Valence(v0) == 3 && Valence(v1) == 3 &&
        !IsBoundary(v0) && !IsBoundary(v1) && FindHalfedge(left, right).IsValid()) {
        return false;
    }

    for (const auto side : Halfedges(v0)) {
        const auto other = ToVertex(side);
        if (other != v1 && other != left && other != right && FindHalfedge(other, v1).IsValid()) {
            return false;
        }
        if (IsBoundary(side) || HasThreeSides(*this, side) || side == v0v1 ||
            PrevHalfedge(side) == v1v0) {
            continue;
        }
        /*
         * A surviving polygon can also contain the target at a nonadjacent
         * corner, even if both endpoint edge links are otherwise disjoint.
         */
        const auto end = PrevHalfedge(side);
        for (auto h = NextHalfedge(side); h != end; h = NextHalfedge(h)) {
            if (ToVertex(h) == v1) {
                return false;
            }
        }
    }

    return true;
}

/**
 * @brief Tests whether the mesh is removal ok.
 * @param e Edge handle in the active mesh.
 * @return True when the mesh is removal ok.
 */
bool Mesh::IsRemovalOk(Edge e) const {
    if (!Available(e)) {
        return false;
    }

    Halfedge h0 = GetHalfedge(e, 0);
    Halfedge h1 = GetHalfedge(e, 1);
    Vertex   v0 = ToVertex(h0);
    Vertex   v1 = ToVertex(h1);
    Face     f0 = GetFace(h0);
    Face     f1 = GetFace(h1);

    if (!f0.IsValid() || !f1.IsValid()) {
        return false;
    }

    if (f0 == f1) {
        return false;
    }

    /*
     * For triangles and quads the two paths excluding the shared endpoints
     * contain at most two corners each. Compare them without visiting any
     * incident face outside this pair.
     */
    const auto a = NextHalfedge(h0);
    const auto b = NextHalfedge(h1);
    const auto c = PrevHalfedge(PrevHalfedge(h0));
    const auto d = PrevHalfedge(PrevHalfedge(h1));
    if ((a == c || NextHalfedge(a) == c) && (b == d || NextHalfedge(b) == d)) {
        const auto x = ToVertex(a), y = ToVertex(c);
        const auto u = ToVertex(b), v = ToVertex(d);
        return x != u && x != v && y != u && y != v;
    }

    for (auto v : Vertices(f0)) {
        if (v != v0 && v != v1) {
            for (auto f : Faces(v)) {
                if (f == f1) {
                    return false;
                }
            }
        }
    }

    return true;
}

/**
 * @brief Removes the edge.
 * @param e Edge handle in the active mesh.
 * @return True if the requested operation succeeds.
 */
bool Mesh::RemoveEdge(Edge e) {
    if (!IsRemovalOk(e)) {
        return false;
    }

    Halfedge h0 = GetHalfedge(e, 0);
    Halfedge h1 = GetHalfedge(e, 1);

    Vertex v0 = ToVertex(h0);
    Vertex v1 = ToVertex(h1);

    Face f0 = GetFace(h0);
    Face f1 = GetFace(h1);

    Halfedge h0Prev = PrevHalfedge(h0);
    Halfedge h0Next = NextHalfedge(h0);
    Halfedge h1Prev = PrevHalfedge(h1);
    Halfedge h1Next = NextHalfedge(h1);

    /*
     * Adjust vertex->halfedge.
     */
    if (GetHalfedge(v0) == h1) {
        SetHalfedge(v0, h0Next);
    }

    if (GetHalfedge(v1) == h0) {
        SetHalfedge(v1, h1Next);
    }

    /*
     * Adjust halfedge->face.
     */
    auto side = h0;
    do {
        auto& link = hconn_(side);
        link.face_ = f1;
        side       = link.next_halfedge_;
    } while (side != h0);

    /*
     * Adjust halfedge->halfedge.
     */
    SetNextHalfedge(h1Prev, h0Next);
    SetNextHalfedge(h0Prev, h1Next);

    /*
     * Adjust face->halfedge.
     */
    if (GetHalfedge(f1) == h1) {
        SetHalfedge(f1, h1Next);
    }

    assert(!fdeleted_[f0]);
    fdeleted_.Set(f0, true);
    ++deleted_faces_;
    assert(!edeleted_[e]);
    edeleted_.Set(e, true);
    ++deleted_edges_;
    has_garbage_ = true;

#ifndef __MESH_NO_RECYCLER__
    {
        auto& arena = RecyclerLocalArena::GetInstance();
        arena.AddFace(f0);
        arena.AddEdge(e);
    }
#endif

    return true;
}

/**
 * @brief Collapses a directed edge into its target vertex.
 * @param h Halfedge handle in the active mesh.
 */
void Mesh::Collapse(Halfedge h) {
    if (!IsCollapseOk(h)) {
        return;
    }
    CollapseUnchecked(h);
}

/**
 * @brief Rewires an already validated edge and removes its incident two-edge loops.
 * @param h Admissible directed edge in an unchanged neighborhood.
 */
void Mesh::CollapseUnchecked(Halfedge h) {
    Halfedge h0 = h;
    Halfedge h1 = PrevHalfedge(h0);
    Halfedge o0 = OppositeHalfedge(h0);
    Halfedge o1 = NextHalfedge(o0);

    /*
     * Remove edge.
     */
    RemoveEdgeHelper(h0);

    /*
     * Remove loops.
     */
    if (NextHalfedge(NextHalfedge(h1)) == h1) {
        RemoveLoopHelper(h1);
    }

    if (NextHalfedge(NextHalfedge(o1)) == o1) {
        RemoveLoopHelper(o1);
    }
}

/**
 * @brief Removes the edge helper.
 * @param h Halfedge handle in the active mesh.
 */
void Mesh::RemoveEdgeHelper(Halfedge h) {
    Halfedge hn = NextHalfedge(h);
    Halfedge hp = PrevHalfedge(h);

    Halfedge o  = OppositeHalfedge(h);
    Halfedge on = NextHalfedge(o);
    Halfedge op = PrevHalfedge(o);

    Face fh = GetFace(h);
    Face fo = GetFace(o);

    Vertex vh = ToVertex(h);
    Vertex vo = ToVertex(o);

    /*
     * Halfedge -> vertex.
     */
    for (const auto hc : Halfedges(vo)) {
        SetVertex(OppositeHalfedge(hc), vh);
    }

    /*
     * Halfedge -> halfedge.
     */
    SetNextHalfedge(hp, hn);
    SetNextHalfedge(op, on);

    /*
     * Face -> halfedge.
     */
    if (fh.IsValid()) {
        SetHalfedge(fh, hn);
    }

    if (fo.IsValid()) {
        SetHalfedge(fo, on);
    }

    /*
     * Vertex -> halfedge.
     */
    if (GetHalfedge(vh) == o) {
        SetHalfedge(vh, hn);
    }

    AdjustOutgoingHalfedge(vh);
    SetHalfedge(vo, Halfedge());

    vdeleted_.Set(vo, true);
    ++deleted_vertices_;
    auto eh = GetEdge(h);
    edeleted_.Set(eh, true);
    ++deleted_edges_;
    has_garbage_ = true;

#ifndef __MESH_NO_RECYCLER__
    {
        auto& arena = RecyclerLocalArena::GetInstance();
        arena.AddVertex(vo);
        arena.AddEdge(eh);
    }
#endif
}

/**
 * @brief Removes the loop helper.
 * @param h Halfedge handle in the active mesh.
 */
void Mesh::RemoveLoopHelper(Halfedge h) {
    Halfedge h0 = h;
    Halfedge h1 = NextHalfedge(h0);
    Halfedge o0 = OppositeHalfedge(h0);
    Halfedge o1 = OppositeHalfedge(h1);
    Vertex   v0 = ToVertex(h0);
    Vertex   v1 = ToVertex(h1);
    Face     fh = GetFace(h0);
    Face     fo = GetFace(o0);

    /*
     * Is it a loop ?
     */
    assert((NextHalfedge(h1) == h0) && (h1 != o0));

    /*
     * Halfedge -> halfedge.
     */
    SetNextHalfedge(h1, NextHalfedge(o0));
    SetNextHalfedge(PrevHalfedge(o0), h1);

    /*
     * Halfedge -> face.
     */
    SetFace(h1, fo);

    /*
     * Vertex -> halfedge.
     */
    SetHalfedge(v0, h1);
    AdjustOutgoingHalfedge(v0);
    SetHalfedge(v1, o1);
    AdjustOutgoingHalfedge(v1);

    /*
     * Face -> halfedge.
     */
    if (fo.IsValid() && GetHalfedge(fo) == o0) {
        SetHalfedge(fo, h1);
    }

    /*
     * Delete stuff.
     */
    if (fh.IsValid()) {
        fdeleted_.Set(fh, true);
        ++deleted_faces_;

#ifndef __MESH_NO_RECYCLER__
        {
            auto& arena = RecyclerLocalArena::GetInstance();
            arena.AddFace(fh);
        }
#endif
    }

    auto eh = GetEdge(h);
    edeleted_.Set(eh, true);
    ++deleted_edges_;
    has_garbage_ = true;

#ifndef __MESH_NO_RECYCLER__
    {
        auto& arena = RecyclerLocalArena::GetInstance();
        arena.AddEdge(eh);
    }
#endif
}

/**
 * @brief Deletes the vertex.
 * @param v Vertex handle in the active mesh.
 */
void Mesh::DeleteVertex(Vertex v) {
    if (!Available(v)) {
        return;
    }

    std::vector<Edge> incidentEdges;
    for (const auto halfedge : Halfedges(v)) {
        incidentEdges.push_back(GetEdge(halfedge));
    }

    /*
     * Collect incident faces.
     */
    std::vector<Face> incidentFaces;
    incidentFaces.reserve(6);

    for (auto f : Faces(v)) {
        incidentFaces.push_back(f);
    }

    /*
     * Delete incident faces.
     */
    DeleteFaces(incidentFaces);

    /*
     * Face deletion may leave pre-existing wire branches attached to the vertex.
     */
    for (const Edge edge : incidentEdges) {
        if (!IsDeleted(edge)) {
            DeleteEdge(edge);
        }
    }

    /*
     * Mark v as deleted if not yet done by DeleteFace().
     */
    if (!vdeleted_[v]) {
        vdeleted_.Set(v, true);
        deleted_vertices_++;
        has_garbage_ = true;

#ifndef __MESH_NO_RECYCLER__
        {
            auto& arena = RecyclerLocalArena::GetInstance();
            arena.AddVertex(v);
        }
#endif
    }
}

/**
 * @brief Deletes the edge.
 * @param e Edge handle in the active mesh.
 */
void Mesh::DeleteEdge(Edge e) {
    if (!Available(e)) {
        return;
    }

    Face f0 = GetFace(GetHalfedge(e, 0));
    Face f1 = GetFace(GetHalfedge(e, 1));

    if (!f0.IsValid() && !f1.IsValid()) {
        const Halfedge halves[]   = {GetHalfedge(e, 0U), GetHalfedge(e, 1U)};
        const Halfedge next[]     = {NextHalfedge(halves[0]), NextHalfedge(halves[1])};
        const Halfedge previous[] = {PrevHalfedge(halves[0]), PrevHalfedge(halves[1])};
        SetNextHalfedge(previous[0], next[1]);
        SetNextHalfedge(previous[1], next[0]);
        DeleteEdgeUnchecked(e);
        for (size_t slot = 0U; slot < 2U; ++slot) {
            const Vertex   vertex   = ToVertex(halves[slot]);
            const Halfedge outgoing = halves[1U - slot];
            if (GetHalfedge(vertex) == outgoing) {
                if (next[slot] == outgoing) {
                    DeleteVertexUnchecked(vertex);
                } else {
                    SetHalfedge(vertex, next[slot]);
                }
            }
        }

        return;
    }

    const Face adjacent[] = {f0, f1};
    DeleteFaces(adjacent);
}

/**
 * @brief Separates pinched boundary vertices only after the entire patch is removed.
 * @param faces Borrowed list of faces, which may contain repeated or stale handles.
 */
void Mesh::DeleteFaces(std::span<const Face> faces) {
    std::vector<Vertex> pinches;
    for (const auto face : faces) {
        if (Available(face)) {
            EraseFace(face, &pinches);
        }
    }

    for (const auto vertex : pinches) {
        if (Available(vertex) && IsBoundary(vertex) && !IsManifold(vertex)) {
            SplitBoundaryFans(vertex);
        }
    }
}

namespace {

/**
 * @brief Tests the surviving link at the origin of a newly exposed boundary halfedge.
 * @param mesh Unedited manifold surface.
 * @param start Selected side whose twin belongs to a surviving face.
 * @param removed Reports selected faces and the existing exterior sector.
 * @return True if the retained faces form a single uninterrupted arc.
 */
bool KeepsOneFan(const Mesh& mesh, Halfedge start, const auto& removed) {
    /*
     * Clockwise traversal starts in a deleted wedge and immediately enters a
     * retained one. A second entry would leave two rims meeting at this vertex.
     */
    const auto vertex    = mesh.FromVertex(start);
    auto       side      = start;
    bool       gap       = false;
    size_t     remaining = mesh.HalfedgesSize();
    do {
        const auto incoming = mesh.OppositeHalfedge(side);
        side                = mesh.NextHalfedge(incoming);
        if (!remaining-- || !mesh.Available(side) || mesh.PrevHalfedge(side) != incoming ||
            mesh.FromVertex(side) != vertex) {
            return false;
        }
        const auto face = mesh.GetFace(side);
        if (!face.IsValid() && mesh.GetHalfedge(vertex) != side) {
            return false;
        }
        if (removed(face)) {
            gap = true;
        } else if (gap) {
            return false;
        }
    } while (side != start);
    return true;
}

/**
 * @brief Predicts the new boundary from the complete selection before any links change.
 * @param mesh Manifold source with one connected fan per vertex.
 * @param faces Original selection. Duplicate handles represent the same removal.
 * @param interior Reports a single face whose vertices all have closed fans.
 * @return False if a selected ring is invalid or if its remaining neighbors form a pinch.
 */
bool CanErasePatch(const Mesh& mesh, std::span<const Face> faces, bool& interior) {
    interior = faces.size() == 1;
    /*
     * Small selections need no scratch allocation. Index larger sets locally,
     * preserving the caller's erase order and the resulting slot representatives.
     */
    constexpr size_t  kLinearLimit = 8;
    std::vector<Face> index;
    if (faces.size() > kLinearLimit) {
        index.assign(faces.begin(), faces.end());
        std::sort(index.begin(), index.end());
        index.erase(std::unique(index.begin(), index.end()), index.end());
        faces = index;
    }
    const auto removed = [&](Face face) {
        return !face.IsValid() ||
               (index.empty() ? std::find(faces.begin(), faces.end(), face) != faces.end()
                              : std::binary_search(faces.begin(), faces.end(), face));
    };

    /*
     * Only a selected side opposite a retained face can add an outgoing rim.
     * All other sectors shrink, disappear or keep their existing boundary.
     */
    const auto admissible = [&](Halfedge side) {
        /*
         * Removing one wedge from a closed fan always leaves one arc.
         */
        if (faces.size() == 1 && !mesh.IsBoundary(mesh.FromVertex(side))) {
            return true;
        }
        interior = false;
        return removed(mesh.GetFace(mesh.OppositeHalfedge(side))) ||
               KeepsOneFan(mesh, side, removed);
    };
    for (auto face : faces) {
        if (!Detail::VisitFaceRing(mesh, face, admissible)) {
            return false;
        }
    }
    return true;
}

}

/**
 * @brief Removes a complete admissible selection in its original traversal order.
 * @param faces Live face handles, with duplicates permitted.
 * @return False without writes for a bad handle or a disconnected surviving fan.
 */
bool Mesh::TryDeleteFaces(std::span<const Face> faces) {
    bool interior = false;
    if (faces.empty() || !CanErasePatch(*this, faces, interior)) {
        return false;
    }
    if (interior) {
        /*
         * The removed loop becomes the complete new boundary. Every vertex
         * has exactly one newly exposed outgoing side and no other boundary.
         */
        const auto face  = faces.front();
        const auto first = GetHalfedge(face);
        auto       side  = first;
        do {
            SetHalfedge(FromVertex(side), side);
            auto& link = hconn_(side);
            link.face_ = Face();
            side       = link.next_halfedge_;
        } while (side != first);
        fdeleted_.Set(face, true);
        ++deleted_faces_;
        has_garbage_ = true;
        return true;
    }

    /*
     * The whole patch has been admitted. Unlink it synchronously without
     * splitting temporary boundary sectors between consecutive removals.
     */
    const Detail::ScopedRecycler scope(Surface::Detail::ScopedRecycler::Mode::Discard);
    for (const auto face : faces) {
        if (!IsDeleted(face)) {
            EraseFace(face, nullptr);
        }
    }
    return true;
}

/**
 * @brief Exchanges owning columns together with all their bound handles and slot counts.
 * @param other Completed local edit. Unrelated snapshots retain their own directories.
 */
void Mesh::SwapState(Mesh& other) noexcept {
    using std::swap;
    swap(vprops_, other.vprops_);
    swap(hprops_, other.hprops_);
    swap(eprops_, other.eprops_);
    swap(fprops_, other.fprops_);
    swap(vpoint_, other.vpoint_);
    swap(vconn_, other.vconn_);
    swap(hconn_, other.hconn_);
    swap(fconn_, other.fconn_);
    swap(vdeleted_, other.vdeleted_);
    swap(edeleted_, other.edeleted_);
    swap(fdeleted_, other.fdeleted_);
    swap(deleted_vertices_, other.deleted_vertices_);
    swap(deleted_edges_, other.deleted_edges_);
    swap(deleted_faces_, other.deleted_faces_);
    swap(has_garbage_, other.has_garbage_);
}

/**
 * @brief Removes a face and separates any new boundary sectors touching at a point.
 * @param f Face to remove. Invalid and previously deleted handles are ignored.
 */
void Mesh::DeleteFace(Face f) {
    DeleteFaces({&f, 1});
}

/**
 * @brief Separates each surviving sector and preserves all custom data on copies.
 * @param vertex Boundary vertex shared by multiple open fans.
 * @return True when at least one sector was separated.
 */
bool Mesh::SplitBoundaryFans(Vertex vertex) {
    const auto first = GetHalfedge(vertex);
    if (!Available(first) || !IsBoundary(first)) {
        return false;
    }

    /*
     * Record incoming and outgoing rim sides before changing any links. Rotating
     * clockwise crosses exactly one face until the next boundary side is reached.
     */
    std::vector<std::pair<Halfedge, Halfedge>> sectors;
    auto                                       out = first;
    do {
        auto next = CwRotatedHalfedge(out);
        while (!IsBoundary(next)) {
            next = CwRotatedHalfedge(next);
        }
        sectors.emplace_back(out, PrevHalfedge(next));
        out = next;
    } while (out != first);

    if (sectors.size() < 2) {
        return false;
    }

    for (const auto& [start, end] : sectors) {
        const auto owner = start == first ? vertex : AddVertex(vertex);
        if (owner != vertex) {
            CopyVertexCustomProperties(vertex, owner);
        }
        SetHalfedge(owner, start);
        SetNextHalfedge(end, start);
        auto side = start;
        do {
            SetVertex(OppositeHalfedge(side), owner);
            side = CwRotatedHalfedge(side);
        } while (side != start);
    }

    return true;
}

/**
 * @brief Unlinks one face, retiring its exposed edges and orphaned vertices.
 * @param f Live face in the active mesh.
 * @param pinches Optional deferred checks for corners meeting a previous boundary.
 */
void Mesh::EraseFace(Face f, std::vector<Vertex>* pinches) {
    fdeleted_.Set(f, true);
    ++deleted_faces_;

#ifndef __MESH_NO_RECYCLER__
    {
        auto& arena = RecyclerLocalArena::GetInstance();
        arena.AddFace(f);
    }
#endif

    /*
     * Keep ordinary polygons on the stack. One overflow array preserves the
     * original corner order for both edge removal and fan updates.
     */
    struct Corner {
        Vertex vertex_;
        Edge   removed_;
    };

    std::array<Corner, 8> local;
    std::vector<Corner>   overflow;
    size_t                count = 0;

    /*
     * For all halfedges of face f do: 1) invalidate face handle. 2) collect all boundary
     * halfedges, set them deleted 3) store vertex handles.
     */
    for (auto hc : Halfedges(f)) {
        /*
         * A pinch can only appear at an existing open fan with both adjacent
         * edges retained. Test the representative before invalidating this face.
         */
        const auto vertex = FromVertex(hc);
        if (pinches && IsBoundary(vertex) && GetHalfedge(vertex) != hc &&
            !IsBoundary(OppositeHalfedge(hc)) && !IsBoundary(OppositeHalfedge(PrevHalfedge(hc)))) {
            pinches->push_back(vertex);
        }
        SetFace(hc, Face());
        const Corner corner{ToVertex(hc), IsBoundary(OppositeHalfedge(hc)) ? GetEdge(hc) : Edge()};
        if (count < local.size()) {
            local[count] = corner;
        } else {
            if (count == local.size()) {
                overflow.reserve(2 * local.size());
                overflow.assign(local.begin(), local.end());
            }
            overflow.push_back(corner);
        }
        ++count;
    }

    const std::span<const Corner> corners(overflow.empty() ? local.data() : overflow.data(), count);
    for (const auto& corner : corners) {
        const auto edge = corner.removed_;
        if (!edge.IsValid()) {
            continue;
        }
        Halfedge h0, h1, next0, next1, prev0, prev1;
        Vertex   v0, v1;
        h0    = GetHalfedge(edge, 0);
        v0    = ToVertex(h0);
        next0 = NextHalfedge(h0);
        prev0 = PrevHalfedge(h0);

        h1    = GetHalfedge(edge, 1);
        v1    = ToVertex(h1);
        next1 = NextHalfedge(h1);
        prev1 = PrevHalfedge(h1);

        /*
         * Adjust next and prev handles.
         */
        SetNextHalfedge(prev0, next1);
        SetNextHalfedge(prev1, next0);

        /*
         * Mark edge deleted.
         */
        if (!edeleted_[edge]) {
            edeleted_.Set(edge, true);
            deleted_edges_++;

#ifndef __MESH_NO_RECYCLER__
            {
                auto& arena = RecyclerLocalArena::GetInstance();
                arena.AddEdge(edge);
            }
#endif
        }

        /*
         * Update v0.
         */
        if (GetHalfedge(v0) == h1) {
            if (next0 == h1) {
                if (!vdeleted_[v0]) {
                    vdeleted_.Set(v0, true);
                    deleted_vertices_++;

#ifndef __MESH_NO_RECYCLER__
                    {
                        auto& arena = RecyclerLocalArena::GetInstance();
                        arena.AddVertex(v0);
                    }
#endif
                }
            } else {
                SetHalfedge(v0, next0);
            }
        }

        /*
         * Update v1.
         */
        if (GetHalfedge(v1) == h0) {
            if (next1 == h0) {
                if (!vdeleted_[v1]) {
                    vdeleted_.Set(v1, true);
                    deleted_vertices_++;

#ifndef __MESH_NO_RECYCLER__
                    {
                        auto& arena = RecyclerLocalArena::GetInstance();
                        arena.AddVertex(v1);
                    }
#endif
                }
            } else {
                SetHalfedge(v1, next1);
            }
        }
    }

    /*
     * Update outgoing halfedge handles of remaining vertices.
     */
    for (const auto& corner : corners) {
        const auto vertex = corner.vertex_;
        if (!IsDeleted(vertex)) {
            AdjustOutgoingHalfedge(vertex);
        }
    }
    has_garbage_ = true;
}

/**
 * @brief Deletes the vertex unchecked.
 * @param v Vertex handle in the active mesh.
 */
void Mesh::DeleteVertexUnchecked(Vertex v) {
    if (IsDeleted(v)) {
        return;
    }

    if (!vdeleted_[v]) {
        vdeleted_.Set(v, true);
        deleted_vertices_++;
        has_garbage_ = true;

#ifndef __MESH_NO_RECYCLER__
        {
            auto& arena = RecyclerLocalArena::GetInstance();
            arena.AddVertex(v);
        }
#endif
    }
}

/**
 * @brief Deletes the edge unchecked.
 * @param e Edge handle in the active mesh.
 */
void Mesh::DeleteEdgeUnchecked(Edge e) {
    if (IsDeleted(e)) {
        return;
    }

    if (!edeleted_[e]) {
        edeleted_.Set(e, true);
        deleted_edges_++;
        has_garbage_ = true;

#ifndef __MESH_NO_RECYCLER__
        {
            auto& arena = RecyclerLocalArena::GetInstance();
            arena.AddEdge(e);
        }
#endif
    }
}

/**
 * @brief Deletes the face unchecked.
 * @param f Face handle in the active mesh.
 */
void Mesh::DeleteFaceUnchecked(Face f) {
    if (IsDeleted(f)) {
        return;
    }

    if (!fdeleted_[f]) {
        fdeleted_.Set(f, true);
        deleted_faces_++;
        has_garbage_ = true;

#ifndef __MESH_NO_RECYCLER__
        {
            auto& arena = RecyclerLocalArena::GetInstance();
            arena.AddFace(f);
        }
#endif
    }
}

/**
 * @brief Detaches the writable state from any existing snapshots.
 */
void Mesh::MakeIndependent() {
    vprops_.MakeIndependent();
    hprops_.MakeIndependent();
    eprops_.MakeIndependent();
    fprops_.MakeIndependent();
}

/**
 * @brief Audits every halfedge in linear time, including disconnected fans.
 * @throws std::runtime_error When a surface invariant fails.
 */
void Mesh::InspectorTroubleshoot() const {
    TroubleshootInspector shoot(this);
    shoot.Check();
}

/**
 * @brief Audits all live elements without using debug-only assertions.
 * @param requireClosed Require at least one face and no open rim.
 * @return False when a structural or geometric invariant fails.
 */
bool Mesh::IsManifoldSurface(bool requireClosed) const {
    try {
        TroubleshootInspector(this).Check(requireClosed);
        return true;
    } catch (const std::runtime_error&) {
        return false;
    }
}

/**
 * @brief Checks the halfedge complex independently of all vertex coordinates.
 * @param requireClosed Reject boundaries and the empty complex.
 * @return True if every live ring and every vertex link is valid.
 */
bool Mesh::IsManifoldTopology(bool requireClosed) const {
    try {
        TroubleshootInspector(this).Check(requireClosed, false);
        return true;
    } catch (const std::runtime_error&) {
        return false;
    }
}

/**
 * @brief Inherits unchanged links, or requires complete fans after connectivity edits.
 * @param candidate Completed operator result.
 * @return False without publishing an empty or malformed candidate.
 */
bool Mesh::TryCommitTopology(const Mesh& candidate) {
    if (!candidate.FacesCount() ||
        (!SharesTopologyWith(candidate) && !candidate.IsManifoldTopology())) {
        return false;
    }
    *this = candidate;
    return true;
}

/**
 * @brief Performs the caller-requested full inspection before publishing.
 * @param candidate Private working snapshot.
 * @param requireClosed Require a closed nonempty solid.
 * @return True if the candidate passed inspection and is now active.
 */
bool Mesh::TryCommit(const Mesh& candidate, bool requireClosed) {
    const auto report = Doctor::Inspect(candidate);
    if (requireClosed ? !report.IsClean() : !report.IsCleanSurface()) {
        return false;
    }
    *this = candidate;
    return true;
}

/**
 * @brief Runs the explicit geometry and contact audit before publishing positions.
 * @param candidate Fixed-topology COW branch.
 * @return True when the new positions are valid for the active topology.
 */
bool Mesh::TryCommitPositions(const Mesh& candidate) {
    return SharesTopologyWith(candidate) && IsManifoldWithoutIntersections(candidate) &&
           RestorePositions(candidate);
}

/**
 * @brief Compacts live slots in place with a relocation table proportional to deleted slots.
 * @throws std::runtime_error When deletion counts disagree with the slot masks.
 */
void Mesh::GarbageCollection() {
    if (!has_garbage_) {
        return;
    }

    const auto nV = VerticesCount();
    const auto nE = EdgesCount();
    const auto nH = HalfedgesCount();
    const auto nF = FacesCount();

    /*
     * A compaction swaps deleted slots in the retained prefix with live entries
     * from the tail. Only old tail indices need a map. Keep these few entries
     * outside the property namespace so user columns cannot collide with them.
     */
    std::vector<Vertex> movedVertices(deleted_vertices_);
    std::vector<Edge>   movedEdges(deleted_edges_);
    std::vector<Face>   movedFaces(deleted_faces_);
    const auto          pack = [&](auto& moved, size_t retained, const auto& swapSlots) {
        using Element = typename std::remove_reference_t<decltype(moved)>::value_type;
        if (moved.empty()) {
            return;
        }

        size_t tail = retained + moved.size();
        for (size_t slot = 0; slot < retained; ++slot) {
            if (!IsDeleted(Element(slot))) {
                continue;
            }

            do {
                --tail;
            } while (tail >= retained && IsDeleted(Element(tail)));
            if (tail < retained) {
                throw std::runtime_error("Invalid deletion count during surface compaction");
            }
            swapSlots(slot, tail);
            moved[tail - retained] = Element(slot);
        }
    };
    pack(movedVertices, nV, [&](size_t a, size_t b) { vprops_.swap(a, b); });
    pack(movedEdges, nE, [&](size_t a, size_t b) {
        eprops_.swap(a, b);
        hprops_.swap(2 * a, 2 * b);
        hprops_.swap(2 * a + 1, 2 * b + 1);
    });
    pack(movedFaces, nF, [&](size_t a, size_t b) { fprops_.swap(a, b); });

    /*
     * Edge pairs move together, so the low bit always preserves orientation.
     * Updating each successor also repairs its predecessor, even when only the
     * source side moved. No existing prefix handle changes its own index.
     */
    const auto remap = [&](Halfedge side) {
        if (!side.IsValid() || side.Index() < nH) {
            return side;
        }
        return GetHalfedge(movedEdges[side.Index() / 2 - nE], side.Index() & 1u);
    };
    if (!movedEdges.empty()) {
        for (size_t i = 0; i < nV; ++i) {
            const Vertex vertex(i);
            SetHalfedge(vertex, remap(GetHalfedge(vertex)));
        }
        for (size_t i = 0; i < nF; ++i) {
            const Face face(i);
            SetHalfedge(face, remap(GetHalfedge(face)));
        }
    }

    for (size_t i = 0; i < nH; ++i) {
        const Halfedge side(i);
        const auto     to   = ToVertex(side);
        const auto     face = GetFace(side);
        if (to.Index() >= nV) {
            SetVertex(side, movedVertices[to.Index() - nV]);
        }
        if (!movedEdges.empty()) {
            SetNextHalfedge(side, remap(NextHalfedge(side)));
        }
        if (face.IsValid() && face.Index() >= nF) {
            SetFace(side, movedFaces[face.Index() - nF]);
        }
    }

    /*
     * Finally resize arrays.
     */
    vprops_.resize(nV);
    vprops_.FreeMemory();
    hprops_.resize(nH);
    hprops_.FreeMemory();
    eprops_.resize(nE);
    eprops_.FreeMemory();
    fprops_.resize(nF);
    fprops_.FreeMemory();

    deleted_vertices_ = deleted_edges_ = deleted_faces_ = 0;
    has_garbage_                                        = false;
}

}
