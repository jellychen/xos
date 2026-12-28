/**
 * @file mesh.h
 * @brief Defines the editable halfedge mesh and its snapshot and property interfaces.
 */

#ifndef TS_SURFACE_MESH_H
#define TS_SURFACE_MESH_H

#include "base/require.h"
#include "base/math/vertex-stencil.h"
#include "types.h"
#include "element-range.h"
#include "ring-iterator.h"
#include "vertex-connectivity.h"
#include "halfedge-connectivity.h"
#include "face-connectivity.h"
#include "recycler.h"
#include "recycler-local-arena.h"

#include <span>

namespace XOS::TS::Sculpter {
class Session;
}

namespace XOS::TS::Surface {

namespace Chamfer::E {
class PatchBuilder;
}

namespace Manifold {
class Builder;
}

namespace DeformationOps {
namespace Detail {
class PositionDrag;
}

class OPSubstantializeContext;
class OP;
};

namespace VertexOps {
class OP;
};

namespace EdgeOps {
class OP;
};

namespace FaceOps {
class OP;
};

namespace UVOps {
class OP;
};

namespace MiscOps {
class OP;
};

namespace StatisticsOps {
class OP;
};

namespace Detail {
class VertexMotion;
class BooleanTransfer;
}

/**
 * @brief Owns halfedge connectivity and typed property columns shared with snapshots.
 */
class Mesh {
    friend class AccessAccelerator;
    friend class MirrorEditor;
    friend class ModifierStack;
    friend class Detail::BooleanTransfer;
    friend class Detail::VertexMotion;

    friend class Manifold::Builder;
    friend class Chamfer::E::PatchBuilder;

    friend class DeformationOps::OP;
    friend class DeformationOps::OPSubstantializeContext;
    friend class DeformationOps::Detail::PositionDrag;
    friend class VertexOps::OP;
    friend class EdgeOps::OP;
    friend class FaceOps::OP;
    friend class UVOps::OP;
    friend class MiscOps::OP;
    friend class StatisticsOps::OP;

    friend class TroubleshootInspector;
    friend class Sculpter::Session;

public:

    template <class, class>
    friend class ElementIterator;
    using VertexIterator                 = ElementIterator<Mesh, Vertex>;
    using VertexContainer                = ElementRange<VertexIterator>;
    using HalfedgeIterator               = ElementIterator<Mesh, Halfedge>;
    using HalfedgeContainer              = ElementRange<HalfedgeIterator>;
    using EdgeIterator                   = ElementIterator<Mesh, Edge>;
    using EdgeContainer                  = ElementRange<EdgeIterator>;
    using FaceIterator                   = ElementIterator<Mesh, Face>;
    using FaceContainer                  = ElementRange<FaceIterator>;
    using VertexAroundVertexCirculator   = RingIterator<Mesh, Vertex, Vertex>;
    using HalfedgeAroundVertexCirculator = RingIterator<Mesh, Vertex, Halfedge>;
    using EdgeAroundVertexCirculator     = RingIterator<Mesh, Vertex, Edge>;
    using FaceAroundVertexCirculator     = RingIterator<Mesh, Vertex, Face>;
    using VertexAroundFaceCirculator     = RingIterator<Mesh, Face, Vertex>;
    using HalfedgeAroundFaceCirculator   = RingIterator<Mesh, Face, Halfedge>;

    /**
     * @brief Initializes the mesh with its default state.
     */
    Mesh();

    /**
     * @brief Releases the resources held by this mesh.
     */
    virtual ~Mesh();

    /**
     * @brief Constructs the mesh from an existing instance.
     * @param rhs Source value or right operand.
     */
    Mesh(const Mesh& rhs) {
        operator=(rhs);
    }

    /**
     * @brief Assigns the supplied state to this instance.
     * @param rhs Right operand of the comparison or arithmetic operation.
     * @return Reference to the updated instance.
     */
    Mesh& operator=(const Mesh& rhs);

    /**
     * @brief Creates a mesh snapshot that shares property pages until the first write.
     * @return Shared ownership of the new snapshot.
     */
    std::shared_ptr<Mesh> MakeSnapshot() const;

    /**
     * @brief Tests whether a retained snapshot still describes the current geometry.
     * @param snapshot Source version retained for the entire edit.
     * @return True if positions, connectivity and deletion flags still share their COW storage.
     */
    [[nodiscard]] bool SharesGeometryWith(const Mesh& snapshot) const noexcept;

    /**
     * @brief Checks that publishing an edit cannot overwrite intervening attribute changes.
     * @param snapshot Retained version against which the edit was prepared.
     * @return True for identical geometry and custom property directories.
     */
    [[nodiscard]] bool SharesStateWith(const Mesh& snapshot) const noexcept {
        return vprops_.SharesStorageWith(snapshot.vprops_) &&
               hprops_.SharesStorageWith(snapshot.hprops_) &&
               eprops_.SharesStorageWith(snapshot.eprops_) &&
               fprops_.SharesStorageWith(snapshot.fprops_);
    }

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    uintptr_t GetPtr() const;

    /**
     * @brief Retrieves the raw ptr of the mesh.
     * @return Borrowed pointer to the raw ptr, valid while its owner retains the storage.
     */
    Mesh* RawPtr() {
        return this;
    }

    /**
     * @brief Replaces the stored elements with the supplied contents.
     * @param rhs Source value or right operand.
     * @return Reference to this instance after assignment.
     */
    Mesh& assign(const Mesh& rhs);

    /**
     * @brief Appends a vertex at the supplied position.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     * @return Handle of the requested vertex.
     */
    Vertex AddVertex(Scalar x, Scalar y, Scalar z);

    /**
     * @brief Appends a vertex at the supplied position.
     * @param p Point in model coordinates.
     * @return Handle of the requested vertex.
     */
    Vertex AddVertex(const Point& p);

    /**
     * @brief Appends a vertex at the supplied position.
     * @param vertex Vertex handle in the active mesh.
     * @return Handle of the requested vertex.
     */
    Vertex AddVertex(const Vertex& vertex);

    /**
     * @brief Appends a polygon with the supplied corner order.
     * @param vertices Vertex data in traversal order.
     * @return Handle of the requested face.
     */
    Face AddFace(const std::vector<Vertex>& vertices);

    /**
     * @brief Adds the loose edge.
     * @param first First element or initial index.
     * @param second Second element or index.
     * @return Handle of the requested halfedge.
     */
    Halfedge AddLooseEdge(Vertex first, Vertex second);

    /**
     * @brief Appends one triangle with the given winding.
     * @param v0 First corner in boundary order.
     * @param v1 Second corner in boundary order.
     * @param v2 Third corner in boundary order.
     * @return Handle of the requested face.
     */
    Face AddTriangle(Vertex v0, Vertex v1, Vertex v2);

    /**
     * @brief Appends one quadrilateral with the given winding.
     * @param v0 First corner in boundary order.
     * @param v1 Second corner in boundary order.
     * @param v2 Third corner in boundary order.
     * @param v3 Fourth corner in boundary order.
     * @return Handle of the requested face.
     */
    Face AddQuad(Vertex v0, Vertex v1, Vertex v2, Vertex v3);

    /**
     * @brief Retrieves the vertices size of the mesh.
     * @return Vertices size.
     */
    size_t VerticesSize() const {
        return vprops_.size();
    }

    /**
     * @brief Retrieves the halfedges size of the mesh.
     * @return Halfedges size.
     */
    size_t HalfedgesSize() const {
        return hprops_.size();
    }

    /**
     * @brief Retrieves the edges size of the mesh.
     * @return Edges size.
     */
    size_t EdgesSize() const {
        return eprops_.size();
    }

    /**
     * @brief Retrieves the faces size of the mesh.
     * @return Faces size.
     */
    size_t FacesSize() const {
        return fprops_.size();
    }

    /**
     * @brief Counts the stored vertices.
     * @return Number of active vertices.
     */
    size_t VerticesCount() const {
        return VerticesSize() - deleted_vertices_;
    }

    /**
     * @brief Counts the directed halfedges.
     * @return Number of halfedges in the active range.
     */
    size_t HalfedgesCount() const {
        return HalfedgesSize() - 2 * deleted_edges_;
    }

    /**
     * @brief Counts the undirected edges.
     * @return Number of edges in the active range.
     */
    size_t EdgesCount() const {
        return EdgesSize() - deleted_edges_;
    }

    /**
     * @brief Counts the stored polygons.
     * @return Number of active polygons.
     */
    size_t FacesCount() const {
        return FacesSize() - deleted_faces_;
    }

    /**
     * @brief Tests whether the geometry has no elements.
     * @return True when the active range is empty.
     */
    bool IsEmpty() const {
        return VerticesCount() == 0;
    }

    /**
     * @brief Removes the stored contents of the mesh.
     */
    void clear();

    /**
     * @brief Releases unused storage held by the current instance.
     */
    void FreeMemory();

    /**
     * @brief Reserves capacity for subsequent insertions.
     * @param nvertices Nvertices.
     * @param nedges Nedges.
     * @param nfaces Nfaces.
     */
    void reserve(size_t nvertices, size_t nedges, size_t nfaces);

    /**
     * @brief Compacts live slots in place and invalidates previously held element indices.
     * @throws std::runtime_error When deletion counts disagree with the slot masks.
     */
    void GarbageCollection();

    /**
     * @brief Checks whether the element is marked for garbage collection.
     * @param v Vertex handle in the active mesh.
     * @return True if the element is marked for deletion.
     */
    bool IsDeleted(Vertex v) const {
        return vdeleted_[v];
    }

    /**
     * @brief Checks whether the element is marked for garbage collection.
     * @param h Halfedge handle in the active mesh.
     * @return True if the element is marked for deletion.
     */
    bool IsDeleted(Halfedge h) const {
        return edeleted_[GetEdge(h)];
    }

    /**
     * @brief Checks whether the element is marked for garbage collection.
     * @param e Edge handle in the active mesh.
     * @return True if the element is marked for deletion.
     */
    bool IsDeleted(Edge e) const {
        return edeleted_[e];
    }

    /**
     * @brief Checks whether the element is marked for garbage collection.
     * @param f Face handle in the active mesh.
     * @return True if the element is marked for deletion.
     */
    bool IsDeleted(Face f) const {
        return fdeleted_[f];
    }

    /**
     * @brief Checks whether the referenced element is valid.
     * @param v Vertex handle in the active mesh.
     * @return True if the requested invariants hold.
     */
    bool IsValid(Vertex v) const {
        return v.Index() < VerticesSize();
    }

    /**
     * @brief Checks whether the referenced element is valid.
     * @param h Halfedge handle in the active mesh.
     * @return True if the requested invariants hold.
     */
    bool IsValid(Halfedge h) const {
        return h.Index() < HalfedgesSize();
    }

    /**
     * @brief Checks whether the referenced element is valid.
     * @param e Edge handle in the active mesh.
     * @return True if the requested invariants hold.
     */
    bool IsValid(Edge e) const {
        return e.Index() < EdgesSize();
    }

    /**
     * @brief Checks whether the referenced element is valid.
     * @param f Face handle in the active mesh.
     * @return True if the requested invariants hold.
     */
    bool IsValid(Face f) const {
        return f.Index() < FacesSize();
    }

    /**
     * @brief Tests whether the requested resource can be used.
     * @param v Vertex handle in the active mesh.
     * @return True if the requested operation succeeds.
     */
    bool Available(Vertex v) const {
        return IsValid(v) && !IsDeleted(v);
    }

    /**
     * @brief Tests whether the requested resource can be used.
     * @param h Halfedge handle in the active mesh.
     * @return True if the requested operation succeeds.
     */
    bool Available(Halfedge h) const {
        return IsValid(h) && !IsDeleted(h);
    }

    /**
     * @brief Tests whether the requested resource can be used.
     * @param e Edge handle in the active mesh.
     * @return True if the requested operation succeeds.
     */
    bool Available(Edge e) const {
        return IsValid(e) && !IsDeleted(e);
    }

    /**
     * @brief Tests whether the requested resource can be used.
     * @param f Face handle in the active mesh.
     * @return True if the requested operation succeeds.
     */
    bool Available(Face f) const {
        return IsValid(f) && !IsDeleted(f);
    }

    /**
     * @brief Retrieves the halfedge.
     * @param v Vertex handle in the active mesh.
     * @return Handle of the requested halfedge.
     */
    Halfedge GetHalfedge(Vertex v) const {
        return vconn_[v].halfedge_;
    }

    /**
     * @brief Updates the halfedge.
     * @param v Vertex handle in the active mesh.
     * @param h Halfedge handle in the active mesh.
     */
    void SetHalfedge(Vertex v, Halfedge h) {
        if (h != vconn_[v].halfedge_) {
            vconn_(v, true).halfedge_ = h;
        }
    }

    /**
     * @brief Finds an outgoing halfedge of the supplied vertex.
     * @param v Vertex handle in the active mesh.
     * @return Out halfedge.
     */
    Halfedge OutHalfedge(Vertex v) const {
        return GetHalfedge(v);
    }

    /**
     * @brief Updates the out halfedge.
     * @param v Vertex handle in the active mesh.
     * @param h Halfedge handle in the active mesh.
     */
    void SetOutHalfedge(Vertex v, Halfedge h) {
        SetHalfedge(v, h);
    }

    /**
     * @brief Checks whether the element touches an open boundary.
     * @param v Vertex handle in the active mesh.
     * @return True if the element is incident to the mesh boundary.
     */
    bool IsBoundary(Vertex v) const {
        Halfedge h(GetHalfedge(v));
        return (!(h.IsValid() && GetFace(h).IsValid()));
    }

    /**
     * @brief Tests whether the mesh is isolated.
     * @param v Vertex handle in the active mesh.
     * @return True if the vertex has no incident edges.
     */
    bool IsIsolated(Vertex v) const {
        return !GetHalfedge(v).IsValid();
    }

    /**
     * @brief Checks the reachable vertex fan for multiple open boundary sectors.
     * @param v Vertex handle in the active mesh.
     * @return True for at most one rim in this fan. Use InspectorTroubleshoot for all fans.
     */
    bool IsManifold(Vertex v) const {
        if (!Available(v)) {
            return false;
        }
        const auto first = GetHalfedge(v);
        if (!first.IsValid()) {
            return true;
        }

        auto   side      = first;
        bool   boundary  = false;
        size_t remaining = HalfedgesSize();
        do {
            if (!remaining-- || !Available(side) || FromVertex(side) != v) {
                return false;
            }
            if (IsBoundary(side)) {
                if (boundary) {
                    return false;
                }
                boundary = true;
            }
            side = CwRotatedHalfedge(side);
        } while (side != first);

        return true;
    }

    /**
     * @brief Converts the input to vertex.
     * @param h Halfedge handle in the active mesh.
     * @return Vertex at the tip of the halfedge.
     */
    Vertex ToVertex(Halfedge h) const {
        return hconn_[h].vertex_;
    }

    /**
     * @brief Computes the target result for halfedge connectivity.
     * @param h Halfedge handle in the active mesh.
     * @return Target.
     */
    Vertex Target(Halfedge h) const {
        return ToVertex(h);
    }

    /**
     * @brief Returns the source vertex of a directed halfedge.
     * @param h Halfedge handle in the active mesh.
     * @return Vertex at the tail of the halfedge.
     */
    Vertex FromVertex(Halfedge h) const {
        return ToVertex(OppositeHalfedge(h));
    }

    /**
     * @brief Computes the source result for halfedge connectivity.
     * @param h Halfedge handle in the active mesh.
     * @return Source.
     */
    Vertex Source(Halfedge h) const {
        return FromVertex(h);
    }

    /**
     * @brief Converts the input to vertex position.
     * @param h Halfedge handle in the active mesh.
     * @return Borrowed vertex position reference, valid while the underlying storage is unchanged.
     */
    const Point& ToVertexPosition(Halfedge h) const {
        return GetPosition(ToVertex(h));
    }

    /**
     * @brief Looks up the position of the halfedge source vertex.
     * @param h Halfedge handle in the active mesh.
     * @return Borrowed from vertex position reference, valid while the underlying storage is
     *     unchanged.
     */
    const Point& FromVertexPosition(Halfedge h) const {
        return GetPosition(FromVertex(h));
    }

    /**
     * @brief Updates the vertex.
     * @param h Halfedge handle in the active mesh.
     * @param v Vertex handle in the active mesh.
     */
    void SetVertex(Halfedge h, Vertex v) {
        if (v != hconn_[h].vertex_) {
            hconn_(h, true).vertex_ = v;
        }
    }

    /**
     * @brief Retrieves the face.
     * @param h Halfedge handle in the active mesh.
     * @return Handle of the requested face.
     */
    Face GetFace(Halfedge h) const {
        return hconn_[h].face_;
    }

    /**
     * @brief Updates the face.
     * @param h Halfedge handle in the active mesh.
     * @param f Face handle in the active mesh.
     */
    void SetFace(Halfedge h, Face f) {
        if (f != hconn_[h].face_) {
            hconn_(h, true).face_ = f;
        }
    }

    /**
     * @brief Follows the next halfedge of the current face loop.
     * @param h Halfedge handle in the active mesh.
     * @return Following directed edge in the same loop.
     */
    Halfedge NextHalfedge(Halfedge h) const {
        return hconn_[h].next_halfedge_;
    }

    /**
     * @brief Advances a specified number of steps around a face loop.
     * @param h Halfedge handle in the active mesh.
     * @param steps Number of steps to take.
     * @return Next n halfedge.
     */
    Halfedge NextNHalfedge(Halfedge h, unsigned int steps = 1) const {
        if (0 == steps) {
            return h;
        } else if (1 == steps) {
            return NextHalfedge(h);
        } else {
            /*
             * Otherwise, iterate through the specified number of steps.
             */
            for (unsigned int i = 0; i < steps; ++i) {
                h = NextHalfedge(h);
            }

            return h;
        }
    }

    /**
     * @brief Updates the next halfedge.
     * @param h Halfedge handle in the active mesh.
     * @param nh Halfedge used for this operation.
     */
    void SetNextHalfedge(Halfedge h, Halfedge nh) {
        if (nh != hconn_[h].next_halfedge_) {
            hconn_(h, true).next_halfedge_ = nh;
        }

        if (h != hconn_[nh].prev_halfedge_) {
            hconn_(nh, true).prev_halfedge_ = h;
        }
    }

    /**
     * @brief Updates the next.
     * @param h Halfedge handle in the active mesh.
     * @param nh Halfedge used for this operation.
     */
    void SetNext(Halfedge h, Halfedge nh) {
        SetNextHalfedge(h, nh);
    }

    /**
     * @brief Updates the prev halfedge.
     * @param h Halfedge handle in the active mesh.
     * @param ph Halfedge used for this operation.
     */
    void SetPrevHalfedge(Halfedge h, Halfedge ph) {
        if (ph != hconn_[h].prev_halfedge_) {
            hconn_(h, true).prev_halfedge_ = ph;
        }

        if (h != hconn_[ph].next_halfedge_) {
            hconn_(ph, true).next_halfedge_ = h;
        }
    }

    /**
     * @brief Updates the prev.
     * @param h Halfedge handle in the active mesh.
     * @param ph Halfedge used for this operation.
     */
    void SetPrev(Halfedge h, Halfedge ph) {
        SetPrevHalfedge(h, ph);
    }

    /**
     * @brief Follows the previous halfedge of the current face loop.
     * @param h Halfedge handle in the active mesh.
     * @return Preceding directed edge in the same loop.
     */
    Halfedge PrevHalfedge(Halfedge h) const {
        return hconn_[h].prev_halfedge_;
    }

    /**
     * @brief Moves backward the requested number of steps around the face loop.
     * @param h Halfedge handle in the active mesh.
     * @param steps Number of steps to take.
     * @return Prev n halfedge.
     */
    Halfedge PrevNHalfedge(Halfedge h, unsigned int steps = 1) const {
        if (0 == steps) {
            return h;
        } else if (1 == steps) {
            return PrevHalfedge(h);
        } else {
            /*
             * Otherwise, iterate through the specified number of steps.
             */
            for (unsigned int i = 0; i < steps; ++i) {
                h = PrevHalfedge(h);
            }

            return h;
        }
    }

    /**
     * @brief Retrieves the directed halfedge on the opposite side of the same edge.
     * @param h Halfedge handle in the active mesh.
     * @return Twin halfedge with the opposite direction.
     */
    Halfedge OppositeHalfedge(Halfedge h) const {
        return Halfedge((h.Index() & 1) ? h.Index() - 1 : h.Index() + 1);
    }

    /**
     * @brief Rotates a halfedge counterclockwise around its source vertex.
     * @param h Halfedge handle in the active mesh.
     * @return Ccw rotated halfedge.
     */
    Halfedge CcwRotatedHalfedge(Halfedge h) const {
        return OppositeHalfedge(PrevHalfedge(h));
    }

    /**
     * @brief Rotates a halfedge clockwise around its source vertex.
     * @param h Halfedge handle in the active mesh.
     * @return Cw rotated halfedge.
     */
    Halfedge CwRotatedHalfedge(Halfedge h) const {
        return NextHalfedge(OppositeHalfedge(h));
    }

    /**
     * @brief Retrieves the edge.
     * @param h Halfedge handle in the active mesh.
     * @return Handle of the requested edge.
     */
    Edge GetEdge(Halfedge h) const {
        return Edge(h.Index() >> 1);
    }

    /**
     * @brief Checks whether the element touches an open boundary.
     * @param h Halfedge handle in the active mesh.
     * @return True if the element is incident to the mesh boundary.
     */
    bool IsBoundary(Halfedge h) const {
        return !GetFace(h).IsValid();
    }

    /**
     * @brief Retrieves the halfedge.
     * @param e Edge handle in the active mesh.
     * @param i Element index.
     * @return Handle of the requested halfedge.
     */
    Halfedge GetHalfedge(Edge e, unsigned int i) const {
        assert(i <= 1);
        return Halfedge((e.Index() << 1) + i);
    }

    /**
     * @brief Retrieves the vertex.
     * @param e Edge handle in the active mesh.
     * @param i Element index.
     * @return Handle of the requested vertex.
     */
    Vertex GetVertex(Edge e, unsigned int i) const {
        assert(i <= 1);
        return ToVertex(GetHalfedge(e, i));
    }

    /**
     * @brief Retrieves the face.
     * @param e Edge handle in the active mesh.
     * @param i Element index.
     * @return Handle of the requested face.
     */
    Face GetFace(Edge e, unsigned int i) const {
        assert(i <= 1);
        return GetFace(GetHalfedge(e, i));
    }

    /**
     * @brief Checks whether the element touches an open boundary.
     * @param e Edge handle in the active mesh.
     * @return True if the element is incident to the mesh boundary.
     */
    bool IsBoundary(Edge e) const {
        return (IsBoundary(GetHalfedge(e, 0)) || IsBoundary(GetHalfedge(e, 1)));
    }

    /**
     * @brief Retrieves the halfedge.
     * @param f Face handle in the active mesh.
     * @return Handle of the requested halfedge.
     */
    Halfedge GetHalfedge(Face f) const {
        return fconn_[f].halfedge_;
    }

    /**
     * @brief Updates the halfedge.
     * @param f Face handle in the active mesh.
     * @param h Halfedge handle in the active mesh.
     */
    void SetHalfedge(Face f, Halfedge h) {
        if (h != fconn_[f].halfedge_) {
            fconn_(f, true).halfedge_ = h;
        }
    }

    /**
     * @brief Checks whether the element touches an open boundary.
     * @param f Face handle in the active mesh.
     * @return True if the element is incident to the mesh boundary.
     */
    bool IsBoundary(Face f) const {
        Halfedge h  = GetHalfedge(f);
        Halfedge hh = h;
        do {
            if (IsBoundary(OppositeHalfedge(h))) {
                return true;
            }
            h = NextHalfedge(h);
        } while (h != hh);
        return false;
    }

    /**
     * @brief Adds the vertex property.
     * @param name Property or resource name.
     * @param t Value used to initialize a new element.
     * @return Add vertex property.
     */
    template <class T>
    inline VertexProperty<T> AddVertexProperty(const std::string& name, const T t = T()) {
        return VertexProperty<T>(vprops_.Add<T>(name, t));
    }

    /**
     * @brief Adds a rest pose sharing the reference coordinate pages until the first write.
     * @param name New point attribute. The name must be unused.
     * @param reference Mesh with matching vertex slots before local refinement.
     * @return Bound column, or an empty handle for a mismatched layout or existing name.
     */
    [[nodiscard]] VertexProperty<Point> AddPositionReference(
        const std::string& name,
        const Mesh&        reference) {
        if (VerticesSize() != reference.VerticesSize() || vprops_.Exists(name)) {
            return {};
        }
        auto column   = std::make_unique<PropertyArray<Point>>(name);
        column->data_ = reference.vpoint_.Array().data_;
        VertexProperty<Point> result{Property<Point>(column.get())};
        vprops_.Arrays().push_back(std::move(column));
        return result;
    }

    /**
     * @brief Retrieves the vertex property.
     * @param name Property or resource name.
     * @return Vertex property.
     */
    template <class T>
    VertexProperty<T> GetVertexProperty(const std::string& name) const {
        return VertexProperty<T>(vprops_.Get<T>(name));
    }

    /**
     * @brief Snapshots a typed vertex column without sharing any mutable descriptor.
     * @param name Vertex property name.
     * @return COW page directory, empty for missing or incompatible columns.
     */
    template <class T>
    [[nodiscard]] typename PropertyArray<T>::VectorType VertexPages(const std::string& name) const {
        const auto property = GetVertexProperty<T>(name);
        return property ? property.Array().data_ : typename PropertyArray<T>::VectorType{};
    }

    /**
     * @brief Publish validated coordinates on an isolated candidate of the same topology.
     * @param pages Position pages in the destination vertex order.
     * @return False without changes for a slot count mismatch.
     */
    [[nodiscard]] bool RestorePositionPages(const PropertyArray<Point>::VectorType& pages) {
        if (pages.size() != VerticesSize()) {
            return false;
        }
        vpoint_.Array().data_ = pages;
        return true;
    }

    /**
     * @brief Ensures storage for the vertex property.
     * @param name Property or resource name.
     * @param t Value used to initialize a new element.
     * @return Ensure vertex property.
     */
    template <class T>
    inline VertexProperty<T> EnsureVertexProperty(const std::string& name, const T t = T()) {
        return VertexProperty<T>(vprops_.GetOrAdd<T>(name, t));
    }

    /**
     * @brief Removes the vertex property.
     * @param p Sample or position in model space.
     */
    template <class T>
    void RemoveVertexProperty(VertexProperty<T>& p) {
        vprops_.Remove(p);
    }

    /**
     * @brief Checks for vertex property.
     * @param name Property or resource name.
     * @return True if vertex property is available.
     */
    bool HasVertexProperty(const std::string& name) const {
        return vprops_.Exists(name);
    }

    /**
     * @brief Adds the halfedge property.
     * @param name Property or resource name.
     * @param t Value used to initialize a new element.
     * @return Add halfedge property.
     */
    template <class T>
    inline HalfedgeProperty<T> AddHalfedgeProperty(const std::string& name, const T t = T()) {
        return HalfedgeProperty<T>(hprops_.Add<T>(name, t));
    }

    /**
     * @brief Adds the edge property.
     * @param name Property or resource name.
     * @param t Value used to initialize a new element.
     * @return Add edge property.
     */
    template <class T>
    inline EdgeProperty<T> AddEdgeProperty(const std::string& name, const T t = T()) {
        return EdgeProperty<T>(eprops_.Add<T>(name, t));
    }

    /**
     * @brief Retrieves the halfedge property.
     * @param name Property or resource name.
     * @return Halfedge property.
     */
    template <class T>
    HalfedgeProperty<T> GetHalfedgeProperty(const std::string& name) const {
        return HalfedgeProperty<T>(hprops_.Get<T>(name));
    }

    /**
     * @brief Retrieves the edge property.
     * @param name Property or resource name.
     * @return Edge property.
     */
    template <class T>
    EdgeProperty<T> GetEdgeProperty(const std::string& name) const {
        return EdgeProperty<T>(eprops_.Get<T>(name));
    }

    /**
     * @brief Ensures storage for the halfedge property.
     * @param name Property or resource name.
     * @param t Value used to initialize a new element.
     * @return Ensure halfedge property.
     */
    template <class T>
    inline HalfedgeProperty<T> EnsureHalfedgeProperty(const std::string& name, const T t = T()) {
        return HalfedgeProperty<T>(hprops_.GetOrAdd<T>(name, t));
    }

    /**
     * @brief Ensures storage for the edge property.
     * @param name Property or resource name.
     * @param t Value used to initialize a new element.
     * @return Ensure edge property.
     */
    template <class T>
    inline EdgeProperty<T> EnsureEdgeProperty(const std::string& name, const T t = T()) {
        return EdgeProperty<T>(eprops_.GetOrAdd<T>(name, t));
    }

    /**
     * @brief Removes the halfedge property.
     * @param p Sample or position in model space.
     */
    template <class T>
    void RemoveHalfedgeProperty(HalfedgeProperty<T>& p) {
        hprops_.Remove(p);
    }

    /**
     * @brief Checks for halfedge property.
     * @param name Property or resource name.
     * @return True if halfedge property is available.
     */
    bool HasHalfedgeProperty(const std::string& name) const {
        return hprops_.Exists(name);
    }

    /**
     * @brief Removes the edge property.
     * @param p Sample or position in model space.
     */
    template <class T>
    void RemoveEdgeProperty(EdgeProperty<T>& p) {
        eprops_.Remove(p);
    }

    /**
     * @brief Checks for edge property.
     * @param name Property or resource name.
     * @return True if edge property is available.
     */
    bool HasEdgeProperty(const std::string& name) const {
        return eprops_.Exists(name);
    }

    /**
     * @brief Retrieves the vertex properties of the mesh.
     * @return Vertex properties.
     */
    std::vector<std::string> VertexProperties() const {
        return vprops_.GetProperties();
    }

    /**
     * @brief Retrieves the halfedge properties of the mesh.
     * @return Halfedge properties.
     */
    std::vector<std::string> HalfedgeProperties() const {
        return hprops_.GetProperties();
    }

    /**
     * @brief Retrieves the edge properties of the mesh.
     * @return Edge properties.
     */
    std::vector<std::string> EdgeProperties() const {
        return eprops_.GetProperties();
    }

    /**
     * @brief Adds the face property.
     * @param name Property or resource name.
     * @param t Value used to initialize a new element.
     * @return Add face property.
     */
    template <class T>
    inline FaceProperty<T> AddFaceProperty(const std::string& name, const T t = T()) {
        return FaceProperty<T>(fprops_.Add<T>(name, t));
    }

    /**
     * @brief Retrieves the face property.
     * @param name Property or resource name.
     * @return Face property.
     */
    template <class T>
    FaceProperty<T> GetFaceProperty(const std::string& name) const {
        return FaceProperty<T>(fprops_.Get<T>(name));
    }

    /**
     * @brief Ensures storage for the face property.
     * @param name Property or resource name.
     * @param t Value used to initialize a new element.
     * @return Ensure face property.
     */
    template <class T>
    inline FaceProperty<T> EnsureFaceProperty(const std::string& name, const T t = T()) {
        return FaceProperty<T>(fprops_.GetOrAdd<T>(name, t));
    }

    /**
     * @brief Removes the face property.
     * @param p Sample or position in model space.
     */
    template <class T>
    void RemoveFaceProperty(FaceProperty<T>& p) {
        fprops_.Remove(p);
    }

    /**
     * @brief Checks for face property.
     * @param name Property or resource name.
     * @return True if face property is available.
     */
    bool HasFaceProperty(const std::string& name) const {
        return fprops_.Exists(name);
    }

    /**
     * @brief Retrieves the face properties of the mesh.
     * @return Face properties.
     */
    std::vector<std::string> FaceProperties() const {
        return fprops_.GetProperties();
    }

    /**
     * @brief Copies the vertex custom properties.
     * @param from Source element.
     * @param to Destination element.
     */
    void CopyVertexCustomProperties(Vertex from, Vertex to);

    /**
     * @brief Copies the halfedge custom properties.
     * @param from Source element.
     * @param to Destination element.
     */
    void CopyHalfedgeCustomProperties(Halfedge from, Halfedge to);

    /**
     * @brief Copies the edge custom properties.
     * @param from Source element.
     * @param to Destination element.
     */
    void CopyEdgeCustomProperties(Edge from, Edge to);

    /**
     * @brief Copies the face custom properties.
     * @param from Source element.
     * @param to Destination element.
     */
    void CopyFaceCustomProperties(Face from, Face to);

    /**
     * @brief Reports the properties registered for each mesh element type.
     */
    void PropertyStats() const;

    /**
     * @brief Retrieves the vertices begin of the mesh.
     * @return Vertices begin.
     */
    VertexIterator VerticesBegin() const {
        return VertexIterator(Vertex(0), this);
    }

    /**
     * @brief Retrieves the vertices end of the mesh.
     * @return Vertices end.
     */
    VertexIterator VerticesEnd() const {
        return VertexIterator(Vertex(static_cast<IndexType>(VerticesSize())), this);
    }

    /**
     * @brief Provides the vertices in storage or incident order.
     * @return Vertices.
     */
    VertexContainer Vertices() const {
        return VertexContainer(VerticesBegin(), VerticesEnd());
    }

    /**
     * @brief Retrieves the halfedges begin of the mesh.
     * @return Halfedges begin.
     */
    HalfedgeIterator HalfedgesBegin() const {
        return HalfedgeIterator(Halfedge(0), this);
    }

    /**
     * @brief Retrieves the halfedges end of the mesh.
     * @return Halfedges end.
     */
    HalfedgeIterator HalfedgesEnd() const {
        return HalfedgeIterator(Halfedge(static_cast<IndexType>(HalfedgesSize())), this);
    }

    /**
     * @brief Provides the directed edges in traversal order.
     * @return Halfedges.
     */
    HalfedgeContainer Halfedges() const {
        return HalfedgeContainer(HalfedgesBegin(), HalfedgesEnd());
    }

    /**
     * @brief Retrieves the edges begin of the mesh.
     * @return Edges begin.
     */
    EdgeIterator EdgesBegin() const {
        return EdgeIterator(Edge(0), this);
    }

    /**
     * @brief Retrieves the edges end of the mesh.
     * @return Edges end.
     */
    EdgeIterator EdgesEnd() const {
        return EdgeIterator(Edge(static_cast<IndexType>(EdgesSize())), this);
    }

    /**
     * @brief Provides the edges in storage or incident order.
     * @return Range borrowing the stored edges.
     */
    EdgeContainer Edges() const {
        return EdgeContainer(EdgesBegin(), EdgesEnd());
    }

    /**
     * @brief Provides the vertices in storage or incident order.
     * @param v Vertex handle in the active mesh.
     * @return Vertices.
     */
    VertexAroundVertexCirculator Vertices(Vertex v) const {
        return VertexAroundVertexCirculator(this, v);
    }

    /**
     * @brief Provides the edges in storage or incident order.
     * @param v Vertex handle in the active mesh.
     * @return Range borrowing the stored edges.
     */
    EdgeAroundVertexCirculator Edges(Vertex v) const {
        return EdgeAroundVertexCirculator(this, v);
    }

    /**
     * @brief Provides the directed edges in traversal order.
     * @param v Vertex handle in the active mesh.
     * @return Halfedges.
     */
    HalfedgeAroundVertexCirculator Halfedges(Vertex v) const {
        return HalfedgeAroundVertexCirculator(this, v);
    }

    /**
     * @brief Retrieves the faces begin of the mesh.
     * @return Faces begin.
     */
    FaceIterator FacesBegin() const {
        return FaceIterator(Face(0), this);
    }

    /**
     * @brief Retrieves the faces end of the mesh.
     * @return Faces end.
     */
    FaceIterator FacesEnd() const {
        return FaceIterator(Face(static_cast<IndexType>(FacesSize())), this);
    }

    /**
     * @brief Provides the faces in storage or incident order.
     * @return Range borrowing the stored faces.
     */
    FaceContainer Faces() const {
        return FaceContainer(FacesBegin(), FacesEnd());
    }

    /**
     * @brief Provides the faces in storage or incident order.
     * @param v Vertex handle in the active mesh.
     * @return Range borrowing the stored faces.
     */
    FaceAroundVertexCirculator Faces(Vertex v) const {
        return FaceAroundVertexCirculator(this, v);
    }

    /**
     * @brief Provides the vertices in storage or incident order.
     * @param f Face handle in the active mesh.
     * @return Vertices.
     */
    VertexAroundFaceCirculator Vertices(Face f) const {
        return VertexAroundFaceCirculator(this, f);
    }

    /**
     * @brief Provides the directed edges in traversal order.
     * @param f Face handle in the active mesh.
     * @return Halfedges.
     */
    HalfedgeAroundFaceCirculator Halfedges(Face f) const {
        return HalfedgeAroundFaceCirculator(this, f);
    }

    /**
     * @brief Inserts the vertex.
     * @param e Edge handle in the active mesh.
     * @param p Point in model coordinates.
     * @return Insert vertex.
     */
    Halfedge InsertVertex(Edge e, const Point& p) {
        return InsertVertex(GetHalfedge(e, 0), AddVertex(p));
    }

    /**
     * @brief Inserts the vertex.
     * @param e Edge handle in the active mesh.
     * @param v Vertex handle in the active mesh.
     * @return Insert vertex.
     */
    Halfedge InsertVertex(Edge e, Vertex v) {
        return InsertVertex(GetHalfedge(e, 0), v);
    }

    /**
     * @brief Inserts the vertex.
     * @param h0 First directed halfedge.
     * @param v Vertex handle in the active mesh.
     * @return Insert vertex.
     */
    Halfedge InsertVertex(Halfedge h0, Vertex v);

    /**
     * @brief Inserts the vertex.
     * @param h Halfedge handle in the active mesh.
     * @param p Point in model coordinates.
     * @return Insert vertex.
     */
    Halfedge InsertVertex(Halfedge h, const Point& p) {
        return InsertVertex(h, AddVertex(p));
    }

    /**
     * @brief Inserts the vertex2.
     * @param h Halfedge handle in the active mesh.
     * @param p Point in model coordinates.
     * @return Insert vertex2.
     */
    Halfedge InsertVertex2(Halfedge h, const Point& p) {
        return InsertVertex2(h, AddVertex(p));
    }

    /**
     * @brief Inserts the vertex2.
     * @param h0 First directed halfedge.
     * @param v Vertex handle in the active mesh.
     * @return Insert vertex2.
     */
    Halfedge InsertVertex2(Halfedge h0, Vertex v) {
        return OppositeHalfedge(NextHalfedge(InsertVertex(h0, v)));
    }

    /**
     * @brief Finds the halfedge.
     * @param start Initial position or index.
     * @param end End position or past-the-end index.
     * @return Handle of the requested halfedge.
     */
    Halfedge FindHalfedge(Vertex start, Vertex end) const;

    /**
     * @brief Finds the edge.
     * @param a Vertex used by the operation.
     * @param b Vertex used by the operation.
     * @return Handle of the requested edge.
     */
    Edge FindEdge(Vertex a, Vertex b) const;

    /**
     * @brief Finds the halfedge point to.
     * @param face Face to process.
     * @param v Vertex handle in the active mesh.
     * @return Handle of the requested halfedge.
     */
    Halfedge FindHalfedgePointTo(Face face, Vertex v) const;

    /**
     * @brief Tests whether the mesh is triangle mesh.
     * @return True if every face has three corners.
     */
    bool IsTriangleMesh() const;

    /**
     * @brief Tests whether the mesh is quad mesh.
     * @return True if every face has four corners.
     */
    bool IsQuadMesh() const;

    /**
     * @brief Checks the link condition, boundary cycles and surviving face orientations.
     * @param v0v1 Directed edge from the vertex to remove to the vertex to retain.
     * @return True if the directed contraction preserves the local surface.
     */
    bool IsCollapseOk(Halfedge v0v1) const;

    /**
     * @brief Contracts an admissible edge to its target and leaves rejected input unchanged.
     * @param h Halfedge handle in the active mesh.
     */
    void Collapse(Halfedge h);

    /**
     * @brief Tests whether the mesh is removal ok.
     * @param e Edge handle in the active mesh.
     * @return True when the mesh is removal ok.
     */
    bool IsRemovalOk(Edge e) const;

    /**
     * @brief Removes the edge.
     * @param e Edge handle in the active mesh.
     * @return True if the requested operation succeeds.
     */
    bool RemoveEdge(Edge e);

    /**
     * @brief Divides the geometry at the specified location.
     * @param f Face handle in the active mesh.
     * @param p Point in model coordinates.
     * @return Split.
     */
    Vertex Split(Face f, const Point& p) {
        Vertex v = AddVertex(p);
        Split(f, v);
        return v;
    }

    /**
     * @brief Divides the geometry at the specified location.
     * @param f Face handle in the active mesh.
     * @param v Vertex handle in the active mesh.
     */
    void Split(Face f, Vertex v);

    /**
     * @brief Divides the geometry at the specified location.
     * @param e Edge handle in the active mesh.
     * @param p Point in model coordinates.
     * @return Split.
     */
    Halfedge Split(Edge e, const Point& p) {
        return Split(e, AddVertex(p));
    }

    /**
     * @brief Replaces the vertex.
     * @param v0 First vertex.
     * @param v1 Second vertex.
     * @return True if the requested operation succeeds.
     */
    bool ReplaceVertex(Vertex v0, Vertex v1);

    /**
     * @brief Divides the geometry at the specified location.
     * @param e Edge handle in the active mesh.
     * @param v Vertex handle in the active mesh.
     * @return Split.
     */
    Halfedge Split(Edge e, Vertex v);

    /**
     * @brief Inserts the edge.
     * @param h0 First directed halfedge.
     * @param h1 Second directed halfedge.
     * @return Insert edge.
     */
    Halfedge InsertEdge(Halfedge h0, Halfedge h1);

    /**
     * @brief Inserts the edge.
     * @param face Face to process.
     * @param v0 First vertex.
     * @param v1 Second vertex.
     * @return Insert edge.
     */
    Halfedge InsertEdge(Face face, Vertex v0, Vertex v1);

    /**
     * @brief Checks the two incident triangles and the proposed replacement diagonal.
     * @param e Edge handle in the active mesh.
     * @return True if both new faces preserve the patch orientation without duplicate edges.
     */
    bool IsFlipOk(Edge e) const;

    /**
     * @brief Exchanges a legal diagonal and leaves inadmissible input unchanged.
     * @param e Edge handle in the active mesh.
     */
    void Flip(Edge e);

    /**
     * @brief Counts the edges incident to the supplied mesh element.
     * @param v Vertex handle in the active mesh.
     * @return Number of incident edges or face corners.
     */
    size_t Valence(Vertex v) const;

    /**
     * @brief Counts the edges incident to the supplied mesh element.
     * @param f Face handle in the active mesh.
     * @return Number of incident edges or face corners.
     */
    size_t Valence(Face f) const;

    /**
     * @brief Tests whether the geometry is degenerate.
     * @param f Face handle in the active mesh.
     * @return True when the mesh is morbid.
     */
    bool IsMorbid(Face f) const;

    /**
     * @brief Tests whether the geometry is degenerate.
     * @param h Halfedge handle in the active mesh.
     * @return True when the mesh is morbid.
     */
    bool IsMorbid(Halfedge h) const;

    /**
     * @brief Tests whether the geometry is degenerate.
     * @param a Edge used by the operation.
     * @param b Edge used by the operation.
     * @return True when the mesh is morbid.
     */
    bool IsMorbid(Edge a, Edge b) const;

    /**
     * @brief Tests whether the geometry is degenerate.
     * @param e Edge handle in the active mesh.
     * @return True when the mesh is morbid.
     */
    bool IsMorbid(Edge e) const;

    /**
     * @brief Finds the incident halfedge ending at the specified vertex.
     * @param vertex Vertex handle in the active mesh.
     * @return Halfedge point to.
     */
    Halfedge HalfedgePointTo(Vertex vertex) const;

    /**
     * @brief Finds the incident halfedge ending at the specified vertex.
     * @param h Halfedge handle in the active mesh.
     * @param vertex Vertex handle in the active mesh.
     * @return Halfedge point to.
     */
    Halfedge HalfedgePointTo(Halfedge h, Vertex vertex) const;

    /**
     * @brief Tests whether the mesh is vertex on face.
     * @param face Face to process.
     * @param vertex Vertex handle in the active mesh.
     * @return True when the mesh is vertex on face.
     */
    bool IsVertexOnFace(Face face, Vertex vertex) const;

    /**
     * @brief Tests whether the mesh is edge on face.
     * @param face Face to process.
     * @param e Edge handle in the active mesh.
     * @return True when the mesh is edge on face.
     */
    bool IsEdgeOnFace(Face face, Edge e) const;

    /**
     * @brief Tests whether the mesh is on same face.
     * @param h0 First directed halfedge.
     * @param h1 Second directed halfedge.
     * @return True when the mesh is on same face.
     */
    bool IsOnSameFace(Halfedge h0, Halfedge h1) const;

    /**
     * @brief Tests whether the mesh is on same face.
     * @param e0 Edge used for this operation.
     * @param e1 Edge used for this operation.
     * @return True when the mesh is on same face.
     */
    bool IsOnSameFace(Edge e0, Edge e1) const;

    /**
     * @brief Finds the halfedge point to vertex.
     * @param face Face to process.
     * @param vertex Vertex handle in the active mesh.
     * @return Handle of the requested halfedge.
     */
    Halfedge FindHalfedgePointToVertex(Face face, Vertex vertex) const;

    /**
     * @brief Computes the combined dir vector result for halfedge connectivity.
     * @param h Halfedge handle in the active mesh.
     * @return Combined dir vector.
     */
    DIR CombinedDirVector(Halfedge h) const;

    /**
     * @brief Computes the midpoint of the directed edge.
     * @param h Halfedge handle in the active mesh.
     * @return Halfedge center position.
     */
    Point HalfedgeCenterPosition(Halfedge h) const;

    /**
     * @brief Performs the vertex adjust outgoing halfedge step for halfedge connectivity.
     * @param v Vertex handle in the active mesh.
     */
    void VertexAdjustOutgoingHalfedge(Vertex v);

    /**
     * @brief Adjusts the outgoing halfedges.
     */
    void AdjustOutgoingHalfedges();

    /**
     * @brief Computes the direction from the source to the target vertex.
     * @param h Halfedge handle in the active mesh.
     * @return Halfedge dir.
     */
    DIR HalfedgeDir(Halfedge h) const;

    /**
     * @brief Performs the break through all vertices step for halfedge connectivity.
     */
    void BreakThroughAllVertices();

    /**
     * @brief Determines whether the selected elements connect across the mesh.
     * @param v Vertex handle in the active mesh.
     */
    void BreakThrough(const Vertex v);

    /**
     * @brief Determines whether the selected elements connect across the mesh.
     * @param v Vertex handle in the active mesh.
     * @param h0 First directed halfedge.
     * @param h1 Second directed halfedge.
     * @return Break through.
     */
    Vertex BreakThrough(const Vertex v, const Halfedge h0, const Halfedge h1);

    /**
     * @brief Deletes the vertex.
     * @param v Vertex handle in the active mesh.
     */
    void DeleteVertex(Vertex v);

    /**
     * @brief Deletes the edge.
     * @param e Edge handle in the active mesh.
     */
    void DeleteEdge(Edge e);

    /**
     * @brief Removes a face, splitting pinched boundary fans while retaining vertex attributes.
     * @param f Face to remove. A missing or previously deleted face has no effect.
     */
    void DeleteFace(Face f);

    /**
     * @brief Removes a patch before separating disconnected vertex fans on its new boundary.
     * @param faces Borrowed face handles valid for the duration of this call.
     */
    void DeleteFaces(std::span<const Face> faces);

    /**
     * @brief Removes one selection without splitting a pinched fan into coincident vertices.
     * @param faces Live face handles. Repeated entries identify a single removal.
     * @pre The input is a manifold, possibly with open boundary loops.
     * @return False for stale handles or a selection that would split a surviving vertex fan.
     * @details Preserves property handles. Reacquire raw references to topology after success.
     */
    [[nodiscard]] bool TryDeleteFaces(std::span<const Face> faces);

    /**
     * @brief Deletes the vertex unchecked.
     * @param v Vertex handle in the active mesh.
     */
    void DeleteVertexUnchecked(Vertex v);

    /**
     * @brief Deletes the edge unchecked.
     * @param e Edge handle in the active mesh.
     */
    void DeleteEdgeUnchecked(Edge e);

    /**
     * @brief Deletes the face unchecked.
     * @param f Face handle in the active mesh.
     */
    void DeleteFaceUnchecked(Face f);

    /**
     * @brief Retrieves the position of a vertex in model coordinates.
     * @param v Vertex handle in the active mesh.
     * @return Position in model coordinates.
     */
    const Point& GetPosition(Vertex v) const {
        return vpoint_[v];
    }

    /**
     * @brief Updates a vertex position in model coordinates.
     * @param v Vertex handle in the active mesh.
     * @param point Point in model coordinates.
     */
    void SetPosition(const Vertex v, const Point& point) {
        if (std::isnan(point[0]) || std::isnan(point[1]) || std::isnan(point[2])) {
            vpoint_.Set(v, Point{0, 0, 0});
        } else {
            vpoint_.Set(v, point);
        }
    }

    /**
     * @brief Receives a generated vertex in model coordinates.
     * @return Handle of the requested vertex.
     * @throws std::runtime_error Vertex must be deleted.
     */
    Vertex NewVertex() {
#ifndef __MESH_NO_RECYCLER__
        {
            auto& arena  = RecyclerLocalArena::GetInstance();
            auto  vertex = arena.ObtainVertex();
            if (vertex.IsValid()) {
                if (!IsDeleted(vertex)) {
                    throw std::runtime_error("vertex must be deleted");
                }
                vdeleted_.Set(vertex, false);
                deleted_vertices_--;
                has_garbage_ = deleted_vertices_ > 0 || deleted_edges_ > 0 || deleted_faces_ > 0;
                return vertex;
            }
        }
#endif

        if (VerticesSize() == kMaxIndex - 1) {
            auto what = "Mesh: cannot allocate vertex, max. index reached";
            throw AllocationException(what);
        }
        vprops_.push_back();
        return Vertex(static_cast<IndexType>(VerticesSize()) - 1);
    }

    /**
     * @brief Creates a new edge.
     * @return Handle of the requested halfedge.
     * @throws std::runtime_error Edge must be deleted.
     */
    Halfedge NewEdge() {
#ifndef __MESH_NO_RECYCLER__
        {
            auto& arena = RecyclerLocalArena::GetInstance();
            auto  edge  = arena.ObtainEdge();
            if (edge.IsValid()) {
                if (!IsDeleted(edge)) {
                    throw std::runtime_error("edge must be deleted");
                }
                edeleted_.Set(edge, false);
                deleted_edges_--;
                has_garbage_ = deleted_vertices_ > 0 || deleted_edges_ > 0 || deleted_faces_ > 0;
                return Halfedge(edge.idx_ * 2);
            }
        }
#endif

        if (HalfedgesSize() == kMaxIndex - 1) {
            auto what = "Mesh: cannot allocate edge, max. index reached";
            throw AllocationException(what);
        }

        eprops_.push_back();
        hprops_.push_back();
        hprops_.push_back();

        Halfedge h0(static_cast<IndexType>(HalfedgesSize()) - 2);
        Halfedge h1(static_cast<IndexType>(HalfedgesSize()) - 1);

        return h0;
    }

    /**
     * @brief Creates a new edge.
     * @param start Initial position or index.
     * @param end End position or past-the-end index.
     * @return Handle of the requested halfedge.
     * @throws std::runtime_error Edge must be deleted.
     */
    Halfedge NewEdge(Vertex start, Vertex end) {
        assert(start != end);

#ifndef __MESH_NO_RECYCLER__
        {
            auto& arena = RecyclerLocalArena::GetInstance();
            auto  edge  = arena.ObtainEdge();
            if (edge.IsValid()) {
                if (!IsDeleted(edge)) {
                    throw std::runtime_error("edge must be deleted");
                }
                edeleted_.Set(edge, false);
                deleted_edges_--;
                has_garbage_ = deleted_vertices_ > 0 || deleted_edges_ > 0 || deleted_faces_ > 0;

                Halfedge h0(static_cast<IndexType>(edge.idx_ * 2));
                Halfedge h1(static_cast<IndexType>(edge.idx_ * 2 + 1));

                SetVertex(h0, end);
                SetVertex(h1, start);

                return h0;
            }
        }
#endif

        if (HalfedgesSize() == kMaxIndex - 1) {
            auto what = "Mesh: cannot allocate edge, max. index reached";
            throw AllocationException(what);
        }

        eprops_.push_back();
        hprops_.push_back();
        hprops_.push_back();

        Halfedge h0(static_cast<IndexType>(HalfedgesSize()) - 2);
        Halfedge h1(static_cast<IndexType>(HalfedgesSize()) - 1);

        SetVertex(h0, end);
        SetVertex(h1, start);

        return h0;
    }

    /**
     * @brief Receives a generated polygon in boundary order.
     * @return Handle of the requested face.
     * @throws std::runtime_error Face must be deleted.
     */
    Face NewFace() {
#ifndef __MESH_NO_RECYCLER__
        {
            auto& arena = RecyclerLocalArena::GetInstance();
            auto  face  = arena.ObtainFace();
            if (face.IsValid()) {
                if (!IsDeleted(face)) {
                    throw std::runtime_error("face must be deleted");
                }
                fdeleted_.Set(face, false);
                deleted_faces_--;
                has_garbage_ = deleted_vertices_ > 0 || deleted_edges_ > 0 || deleted_faces_ > 0;
                return face;
            }
        }
#endif

        if (FacesSize() == kMaxIndex - 1) {
            auto what = "Mesh: cannot allocate face, max. index reached";
            throw AllocationException(what);
        }
        fprops_.push_back();
        return Face(static_cast<IndexType>(FacesSize()) - 1);
    }

private:

    /**
     * @brief Restores just the position pages of a compatible fixed-topology snapshot.
     * @param snapshot Validated geometry from the same topology, borrowed for this call.
     * @return False if the connectivity or live slots changed since the snapshot.
     * @details Keeps property handles and custom attributes. Reacquire borrowed position
     * references and read accelerators after success. The caller validates the coordinates.
     */
    [[nodiscard]] bool RestorePositions(const Mesh& snapshot) noexcept;

    /**
     * @brief Compares the COW directories defining vertex, edge and face identity.
     * @param snapshot Retained version of this mesh.
     * @return True only for matching topology and live slots.
     */
    [[nodiscard]] bool SharesTopologyWith(const Mesh& snapshot) const noexcept;

    /**
     * @brief Observes the current position column without pinning its COW pages.
     * @return Non-owning directory identity for edits that can survive a redo.
     */
    [[nodiscard]] std::weak_ptr<const void> ObservePositions() const noexcept {
        return vpoint_.Array().data_.ObserveStorage();
    }

    /**
     * @brief Tests whether a drag still refers to the active position column.
     * @param observed Weak identity last captured by the tool.
     * @return True unless the directory was replaced or detached.
     */
    [[nodiscard]] bool OwnsPositions(const std::weak_ptr<const void>& observed) const noexcept {
        return vpoint_.Array().data_.OwnsStorage(observed);
    }

    /**
     * @brief Exchanges the complete property state of two meshes without cloning descriptors.
     * @param other Completed working mesh. Each object keeps its own face assembly scratch space.
     */
    void SwapState(Mesh& other) noexcept;

    /**
     * @brief Removes coplanar edges in slot order while preserving a rejected normal cache.
     * @return True if any two eligible face loops were joined.
     */
    [[nodiscard]] bool DissolveCoplanarEdges();

    /**
     * @brief Edits only the position column while connectivity remains immutable.
     * @param edit Synchronous callback borrowing the column until it returns.
     * @return True after publishing the modified pages. False discards all changes.
     */
    template <class Edit>
    [[nodiscard]] bool EditPositions(const Edit& edit) {
        auto                  storage = vpoint_.Array();
        VertexProperty<Point> positions{Property<Point>(&storage)};
        if (!edit(positions)) {
            return false;
        }
        vpoint_.Array().data_ = std::move(storage.data_);
        return true;
    }

    /**
     * @brief Computes finite coordinates on the position column alone.
     * @tparam Transform Maps an original vertex and position to a new position.
     * @param transform Callback evaluated once per live slot.
     * @return False without any position writes if a mapped coordinate is not finite.
     */
    template <class Transform>
    [[nodiscard]] bool MapPositions(const Transform& transform);

    /**
     * @brief Unlinks one face in a batch without prematurely separating neighboring fans.
     * @param f Live face about to be removed.
     * @param pinches Receives vertices to recheck after the batch, or null during patch rebuild.
     */
    void EraseFace(Face f, std::vector<Vertex>* pinches);

    /**
     * @brief Separates boundary sectors sharing a single vertex into independent fans.
     * @param vertex Live boundary vertex whose outgoing halfedge represents the first fan.
     * @return True when at least one additional vertex was required.
     */
    bool SplitBoundaryFans(Vertex vertex);

    /**
     * @brief Tests the endpoints and surviving polygon links without reading coordinates.
     * @param side Directed edge on a manifold mesh.
     * @return True if the contraction preserves one fan at each affected vertex.
     */
    bool CanContractLink(Halfedge side) const;

    /**
     * @brief Contracts a halfedge immediately after a successful admissibility check.
     * @param h Directed edge validated by CanContractLink on this version.
     */
    void CollapseUnchecked(Halfedge h);

    using VertexConnectivity   = Detail::VertexConnectivity;
    using HalfedgeConnectivity = Detail::HalfedgeConnectivity;
    using FaceConnectivity     = Detail::FaceConnectivity;

    /**
     * @brief Binds continuous attribute columns once per sequence of edge splits.
     */
    struct SplitChannels {
        /**
         * @brief Borrows property descriptors until their owning mesh changes schema.
         * @param mesh Writable mesh used for all splits.
         */
        explicit SplitChannels(const Mesh& mesh);

        /**
         * @brief Vertex texture coordinates and colors, and independent UVs at face corners.
         */
        VertexProperty<glm::vec2>   uv_;
        VertexProperty<glm::vec3>   color_;
        HalfedgeProperty<glm::vec2> corner_;

        /**
         * @brief Optional interpolation back to the unedited logical vertices.
         */
        VertexProperty<Base::VertexStencil> sources_;
    };

    /**
     * @brief Links an isolated vertex into a directed edge, interpolating its attributes.
     * @param h0 Original directed edge ending at the old endpoint.
     * @param v Inserted vertex.
     * @param channels Columns bound to this mesh for the duration of the split sequence.
     * @param t Projected position along the directed edge, clamped to the unit interval.
     * @return New halfedge from the former endpoint toward the inserted vertex.
     */
    Halfedge SplitSide(Halfedge h0, Vertex v, SplitChannels& channels, double t);

    /**
     * @brief Adjusts the outgoing halfedge.
     * @param v Vertex handle in the active mesh.
     */
    void AdjustOutgoingHalfedge(Vertex v);

    /**
     * @brief Removes the edge helper.
     * @param h Halfedge handle in the active mesh.
     */
    void RemoveEdgeHelper(Halfedge h);

    /**
     * @brief Removes the loop helper.
     * @param h Halfedge handle in the active mesh.
     */
    void RemoveLoopHelper(Halfedge h);

    /**
     * @brief Checks for garbage.
     * @return True if garbage is available.
     */
    bool HasGarbage() const {
        return has_garbage_;
    }

public:

    /**
     * @brief Counts deleted elements available for recycling.
     * @param recycler Recycler.
     */
    void GarbageStatistics(Recycler* recycler);

    /**
     * @brief Detaches the writable state from any existing snapshots.
     */
    void MakeIndependent();

    /**
     * @brief Checks all live fans, polygon cycles, boundary components and deletion counts.
     * @throws std::runtime_error If the mesh is not a valid polygon surface.
     */
    void InspectorTroubleshoot() const;

    /**
     * @brief Checks the complete live surface, including disconnected fans and collapsed edges.
     * @param requireClosed Reject boundaries and empty results for a solid operation.
     * @return True for a valid oriented polygon manifold under the selected boundary rule.
     */
    [[nodiscard]] bool IsManifoldSurface(bool requireClosed = false) const;

    /**
     * @brief Checks only the incidence, ignoring every position and geometric coincidence.
     * @param requireClosed Require at least one face and no open boundary.
     * @return True when all live halfedges, polygons and vertex fans form a manifold.
     */
    [[nodiscard]] bool IsManifoldTopology(bool requireClosed = false) const;

    /**
     * @brief Publishes an operator result with nonempty manifold connectivity.
     * @param candidate Private edit with positions and attributes computed by the operator.
     * @return False for a broken fan, edge or face cycle.
     */
    [[nodiscard]] bool TryCommitTopology(const Mesh& candidate);

    /**
     * @brief Publishes an explicitly diagnosed edit, including a full Doctor inspection.
     * @param candidate Independently edited version. The caller retains ownership.
     * @param requireClosed Reject an empty result and any boundary loop for a solid operation.
     * @return False without changing this mesh on validation failure. Reacquire property handles
     * after successful publication.
     */
    [[nodiscard]] bool TryCommit(const Mesh& candidate, bool requireClosed = false);

    /**
     * @brief Publishes checked coordinates while preserving every other property handle.
     * @param candidate Private working version retaining the same connectivity and live slots.
     * @return False for changed topology, invalid faces, incomplete splits or illegal contacts.
     * @details Only the position directory is exchanged. Reacquire raw point references.
     */
    [[nodiscard]] bool TryCommitPositions(const Mesh& candidate);

    /**
     * @brief Creates the effective faces normal.
     */
    void MakeEffectiveFacesNormal();

    /**
     * @brief Creates the effective faces vertices normal.
     * @return True if the requested operation succeeds.
     */
    bool MakeEffectiveFacesVerticesNormal();

    /**
     * @brief Writes diagnostic data for the current geometry.
     * @param v Vertex handle in the active mesh.
     */
    void Dump(const Vertex& v) const;

    /**
     * @brief Dumps the all vertices.
     */
    void DumpAllVertices() const;

    /**
     * @brief Dumps the face vertices.
     * @param face Face to process.
     */
    void DumpFaceVertices(const Face& face) const;

    /**
     * @brief Dumps the all faces vertices.
     */
    void DumpAllFacesVertices() const;

    /**
     * @brief Dumps the face edges.
     * @param face Face to process.
     */
    void DumpFaceEdges(const Face& face) const;

    /**
     * @brief Dumps the all faces edges.
     */
    void DumpAllFacesEdges() const;

protected:

    /**
     * @brief Add face vertices in storage order.
     */
    std::vector<Vertex> add_face_vertices_;

    /**
     * @brief Add face halfedges in storage order.
     */
    std::vector<Halfedge> add_face_halfedges_;

    /**
     * @brief Add face is new in storage order.
     */
    std::vector<bool> add_face_is_new_;

    /**
     * @brief Add face needs adjust in storage order.
     */
    std::vector<bool> add_face_needs_adjust_;
    using NextCacheEntry = std::pair<Halfedge, Halfedge>;
    using NextCache      = std::vector<NextCacheEntry>;

    /**
     * @brief Add face next cache.
     */
    NextCache add_face_next_cache_;

    /**
     * @brief Vprops.
     */
    PropertyContainer vprops_;

    /**
     * @brief Hprops.
     */
    PropertyContainer hprops_;

    /**
     * @brief Eprops.
     */
    PropertyContainer eprops_;

    /**
     * @brief Fprops.
     */
    PropertyContainer fprops_;

    /**
     * @brief Vpoint.
     */
    VertexProperty<Point> vpoint_;

    /**
     * @brief Vconn.
     */
    VertexProperty<VertexConnectivity> vconn_;

    /**
     * @brief Hconn.
     */
    HalfedgeProperty<HalfedgeConnectivity> hconn_;

    /**
     * @brief Fconn.
     */
    FaceProperty<FaceConnectivity> fconn_;

    /**
     * @brief Flag controlling vdeleted.
     */
    VertexProperty<bool> vdeleted_;

    /**
     * @brief Flag controlling edeleted.
     */
    EdgeProperty<bool> edeleted_;

    /**
     * @brief Flag controlling fdeleted.
     */
    FaceProperty<bool> fdeleted_;

    /**
     * @brief Deleted vertices.
     */
    IndexType deleted_vertices_ = 0;

    /**
     * @brief Deleted edges.
     */
    IndexType deleted_edges_ = 0;

    /**
     * @brief Deleted faces.
     */
    IndexType deleted_faces_ = 0;

    /**
     * @brief Whether the current instance has garbage.
     */
    bool has_garbage_ = false;
};

}

#endif
