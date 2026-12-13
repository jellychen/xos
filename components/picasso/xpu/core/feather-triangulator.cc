/**
 * @file feather-triangulator.cc
 * @brief Resolve exposed edges into nonoverlapping coverage triangles.
 */

/*
 * Copyright 2020 Google Inc.
 * Adapted from the Ganesh triangulators in Skia m144 under the BSD license in LICENSE.
 */

#include "feather-triangulator.h"
#include "comparator.h"
#include "edge-list.h"
#include "event-comparator.h"
#include "poly.h"
#include "skeleton-edge.h"
#include <algorithm>

namespace XOS::Picasso::Xpu::Detail::Mesh {

/**
 * @brief Cosine threshold for clipping an acute offset join.
 */
constexpr static float kCosMiterAngle = 0.97f;
using EdgeType                        = Triangulator::EdgeType;
using Vertex                          = Triangulator::Vertex;
using VertexList                      = Triangulator::VertexList;
using Line                            = Triangulator::Line;
using Edge                            = Triangulator::Edge;
using EdgeList                        = Triangulator::EdgeList;
using Poly                            = Triangulator::Poly;
using Comparator                      = Triangulator::Comparator;
using SkeletonEdge                    = FeatherTriangulator::SkeletonEdge;
using EventList                       = FeatherTriangulator::EventList;
using Event                           = FeatherTriangulator::Event;
using EventComparator                 = FeatherTriangulator::EventComparator;

/**
 * @brief Order collapses by coverage using the same binary heap for both offset passes.
 * @details Small heaps remain on the stack. Larger pointer arrays borrow sweep pages
 * without moving the events or changing tie order.
 */
struct FeatherTriangulator::EventList {
    /**
     * @brief Initial heap storage for common joins, left uninitialized until insertion.
     */
    Event* local_[32];

    /**
     * @brief Current heap prefix, valid until the owning sweep ends.
     */
    Event** entries_ = local_;

    /**
     * @brief Number of events in the initialized prefix.
     */
    std::size_t size_ = 0;

    /**
     * @brief Current pointer capacity in events.
     */
    std::size_t capacity_ = std::size(local_);

    /**
     * @brief Borrowed overflow storage shared with the current mesh.
     */
    Workspace& workspace_;

    /**
     * @brief Ordering for the current offset direction.
     */
    EventComparator comparison_;

    /**
     * @brief Start an empty heap with no dynamic allocation.
     * @param workspace Scratch pages borrowed for this pass.
     * @param comparison Coverage priority of the pending events.
     */
    EventList(Workspace& workspace, EventComparator comparison)
        : workspace_(workspace), comparison_(comparison) {
    }

    /**
     * @brief Append one candidate and restore heap order.
     * @param event Arena-owned candidate, valid until the mesh is emitted.
     * @throws std::bad_alloc If overflow storage cannot grow.
     */
    void Push(Event* event) {
        if (size_ == capacity_) {
            auto** next = workspace_.MakeArrayDefault<Event*>(capacity_ * 2);
            std::copy_n(entries_, size_, next);
            entries_ = next;
            capacity_ *= 2;
        }
        entries_[size_++] = event;
        std::push_heap(entries_, entries_ + size_, comparison_);
    }

    /**
     * @brief Remove the highest priority event before it schedules its successors.
     * @return Borrowed event or null once no candidates remain.
     */
    [[nodiscard]] Event* Pop() noexcept {
        if (!size_) {
            return nullptr;
        }
        std::pop_heap(entries_, entries_ + size_, comparison_);
        return entries_[--size_];
    }
};

/**
 * @brief Schedule a candidate intersection of moving offset endpoints.
 * @param e Segment being processed.
 * @param events Pending collapse queue.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
void FeatherTriangulator::MakeEvent(SkeletonEdge* e, EventList* events) const {
    Vertex* prev = e->prev_->vertex_;
    Vertex* next = e->next_->vertex_;
    if (!prev->partner_ || !next->partner_) {
        return;
    }
    FloatPoint   p;
    std::uint8_t alpha;
    if (Edge::IntersectConnectors(prev, next, p, alpha)) {
        e->event_ = alloc_->Make<Event>(e, p, alpha);
        events->Push(e->event_);
    }
}

/**
 * @brief Schedule a candidate intersection of moving offset endpoints.
 * @param edge Segment being processed.
 * @param v Vertex at the current sweep position.
 * @param dest Surviving endpoint.
 * @param events Pending collapse queue.
 * @param c Lexicographic sweep order.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
void FeatherTriangulator::MakeEvent(
    SkeletonEdge*     edge,
    Vertex*           v,
    Vertex*           dest,
    EventList*        events,
    const Comparator& c) const {
    if (!v->partner_) {
        return;
    }
    Vertex* top    = edge->edge_->top_;
    Vertex* bottom = edge->edge_->bottom_;
    if (!top || !bottom) {
        return;
    }
    Line line = edge->edge_->line_;
    line.c_   = -(dest->point_.x_ * line.a_ + dest->point_.y_ * line.b_);
    Line         bisector(v, v->partner_);
    FloatPoint   p;
    std::uint8_t alpha = dest->alpha_;
    if (line.Intersect(bisector, &p) && !c.SweepLt(p, top->point_) &&
        c.SweepLt(p, bottom->point_)) {
        edge->event_ = alloc_->Make<Event>(edge, p, alpha);
        events->Push(edge->event_);
    }
}

/**
 * @brief Link corresponding vertices of the two offset meshes.
 * @param mesh Vertex chain for the current pass.
 * @param c Lexicographic sweep order.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
void FeatherTriangulator::ConnectPartners(VertexList* mesh, const Comparator& c) {
    for (Vertex* outer = mesh->head_; outer; outer = outer->next_) {
        if (Vertex* inner = outer->partner_) {
            if ((inner->prev_ || inner->next_) && (outer->prev_ || outer->next_)) {
                /*
                 * Connector edges get zero winding, since they're only structural (i.e., to ensure
                 * no 0-0-0 alpha triangles are produced), and shouldn't affect the poly winding
                 * number.
                 */
                this->MakeConnectingEdge(outer, inner, EdgeType::CONNECTOR, c, 0);
                inner->partner_ = outer->partner_ = nullptr;
            }
        }
    }
}

/**
 * @brief Discard edges whose adjacent faces have equal fill status.
 * @param mesh Vertex chain for the current pass.
 */
void FeatherTriangulator::RemoveNonBoundaryEdges(const VertexList& mesh) const {
    EdgeList activeEdges;
    for (Vertex* v = mesh.head_; v != nullptr; v = v->next_) {
        if (!v->IsConnected()) {
            continue;
        }
        Edge* leftEnclosingEdge;
        Edge* rightEnclosingEdge;
        FindEnclosingEdges(*v, activeEdges, &leftEnclosingEdge, &rightEnclosingEdge);
        bool prevFilled = leftEnclosingEdge && this->ApplyFillType(leftEnclosingEdge->winding_);
        for (Edge* e = v->first_edge_above_; e;) {
            Edge* next = e->next_edge_above_;
            activeEdges.Remove(e);
            bool filled = this->ApplyFillType(e->winding_);
            if (filled == prevFilled) {
                e->Disconnect();
            }
            prevFilled = filled;
            e          = next;
        }
        Edge* prev = leftEnclosingEdge;
        for (Edge* e = v->first_edge_below_; e; e = e->next_edge_below_) {
            if (prev) {
                e->winding_ += prev->winding_;
            }
            activeEdges.Insert(e, prev);
            prev = e;
        }
    }
}

/*
 * Note: this is the normal to the edge, but not necessarily unit length.
 */

/**
 * @brief Compute the oriented unit normal for a boundary segment.
 * @param e Segment being processed.
 * @param normal Destination for the unit normal.
 */
static void GetEdgeNormal(const Edge* e, FloatPoint* normal) {
    normal->Set(static_cast<float>(e->line_.a_), static_cast<float>(e->line_.b_));
}

/*
 * Stage 5c: detect and remove "pointy" vertices whose edge normals point in opposite directions
 * and whose adjacent vertices are less than a quarter pixel from an edge. These are guaranteed to
 * invert on stroking.
 */

/**
 * @brief Remove short reversals that would invert the half-pixel offsets.
 * @param boundary Linked contour separating opposite fill states.
 * @param c Lexicographic sweep order.
 */
void FeatherTriangulator::SimplifyBoundary(EdgeList* boundary, const Comparator& c) {
    Edge*      prevEdge = boundary->tail_;
    FloatPoint prevNormal;
    GetEdgeNormal(prevEdge, &prevNormal);
    for (Edge* e = boundary->head_; e != nullptr;) {
        Vertex*    prev = prevEdge->winding_ == 1 ? prevEdge->top_ : prevEdge->bottom_;
        Vertex*    next = e->winding_ == 1 ? e->bottom_ : e->top_;
        FloatPoint normal;
        GetEdgeNormal(e, &normal);

        /*
         * Only an opposing pair of normals can form a reversal. Test its
         * absolute distance before evaluating the other side of the join.
         */
        if (prev == next) {
            boundary->Remove(prevEdge);
            boundary->Remove(e);
            prevEdge = boundary->tail_;
            e        = boundary->head_;
            if (prevEdge) {
                GetEdgeNormal(prevEdge, &prevNormal);
            }
        } else if (
            prevNormal.Dot(normal) < 0.0 && (std::abs(e->Dist(prev->point_)) <= 0.25 ||
                                             std::abs(prevEdge->Dist(next->point_)) <= 0.25)) {
            Edge* join = this->MakeEdge(prev, next, EdgeType::INNER, c);
            if (prev->point_ != next->point_) {
                join->line_.Normalize();
                join->line_ = join->line_ * join->winding_;
            }
            boundary->Insert(join, e);
            boundary->Remove(prevEdge);
            boundary->Remove(e);
            if (join->left_ && join->right_) {
                prevEdge = join->left_;
                e        = join;
            } else {
                prevEdge = boundary->tail_;
                e        = boundary->head_;
            }
            GetEdgeNormal(prevEdge, &prevNormal);
        } else {
            prevEdge   = e;
            prevNormal = normal;
            e          = e->right_;
        }
    }
}

/**
 * @brief Bridge a collapsed vertex to a surviving skeleton endpoint.
 * @param v Vertex at the current sweep position.
 * @param dest Surviving endpoint.
 * @param c Lexicographic sweep order.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
void FeatherTriangulator::ConnectSkeletonEdge(Vertex* v, Vertex* dest, const Comparator& c) {
    if (v == dest) {
        return;
    }
    if (v->synthetic_) {
        this->MakeConnectingEdge(v, dest, EdgeType::CONNECTOR, c, 0);
    } else if (v->partner_) {
        v->partner_->partner_ = dest;
        v->partner_           = nullptr;
    }
}

/**
 * @brief Resolve a collapse and reschedule affected neighboring segments.
 * @param mesh Vertex chain for the current pass.
 * @param c Lexicographic sweep order.
 * @param events Pending collapse queue.
 * @param triangulator Coverage pass owning the offset mesh.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
void FeatherTriangulator::Event::Apply(
    VertexList*          mesh,
    const Comparator&    c,
    EventList*           events,
    FeatherTriangulator* triangulator) {
    if (!edge_) {
        return;
    }
    Vertex*       prev     = edge_->prev_->vertex_;
    Vertex*       next     = edge_->next_->vertex_;
    SkeletonEdge* prevEdge = edge_->prev_->prev_;
    SkeletonEdge* nextEdge = edge_->next_->next_;
    if (!prevEdge || !nextEdge || !prevEdge->edge_ || !nextEdge->edge_) {
        return;
    }
    Vertex* dest        = triangulator->MakeSortedVertex(point_, alpha_, mesh, prev, c);
    dest->synthetic_    = true;
    SkeletonVertex* ssv = triangulator->alloc_->Make<SkeletonVertex>(dest);
    edge_->edge_        = nullptr;
    triangulator->ConnectSkeletonEdge(prev, dest, c);
    triangulator->ConnectSkeletonEdge(next, dest, c);
    prevEdge->next_ = nextEdge->prev_ = ssv;
    ssv->prev_                        = prevEdge;
    ssv->next_                        = nextEdge;
    if (!prevEdge->edge_ || !nextEdge->edge_) {
        return;
    }
    if (prevEdge->event_) {
        prevEdge->event_->edge_ = nullptr;
    }
    if (nextEdge->event_) {
        nextEdge->event_->edge_ = nullptr;
    }
    if (prevEdge->prev_ == nextEdge->next_) {
        triangulator->ConnectSkeletonEdge(prevEdge->prev_->vertex_, dest, c);
        prevEdge->edge_ = nextEdge->edge_ = nullptr;
    } else {
        triangulator->ComputeBisector(prevEdge->edge_, nextEdge->edge_, dest);
        if (dest->partner_) {
            triangulator->MakeEvent(prevEdge, events);
            triangulator->MakeEvent(nextEdge, events);
        } else {
            triangulator->MakeEvent(prevEdge, prevEdge->prev_->vertex_, dest, events, c);
            triangulator->MakeEvent(nextEdge, nextEdge->next_->vertex_, dest, events, c);
        }
    }
}

/**
 * @brief Identify a segment inside overlapping offset regions.
 * @param e Segment being processed.
 * @return True for segments inside the overlap.
 */
static bool IsOverlapEdge(Edge* e) {
    if (e->type_ == EdgeType::OUTER) {
        return e->winding_ != 0 && e->winding_ != 1;
    } else if (e->type_ == EdgeType::INNER) {
        return e->winding_ != 0 && e->winding_ != -2;
    } else {
        return false;
    }
}

/*
 * This is a stripped-down version of Tessellate() which computes edges which
 * join two filled regions, which represent overlap regions, and collapses them.
 */

/**
 * @brief Process skeleton events in coverage order to resolve overlapping offsets.
 * @param mesh Vertex chain for the current pass.
 * @param c Lexicographic sweep order.
 * @param comp Priority order for opposing collapse directions.
 * @return True when overlap events require another tessellation.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
bool FeatherTriangulator::CollapseOverlapRegions(
    VertexList*       mesh,
    const Comparator& c,
    EventComparator   comp) {
    EdgeList  activeEdges;
    EventList events(*alloc_, comp);
    /*
     * Edges enter the skeleton at their later endpoint. Both vertices have already
     * been visited, so the per-pass vertex links replace a pointer-keyed hash table.
     * Preserve insertion order separately from the mutable skeleton topology.
     */
    SkeletonEdge*  first = nullptr;
    SkeletonEdge** tail  = &first;
    for (Vertex* v = mesh->head_; v != nullptr; v = v->next_) {
        v->skeleton_ = nullptr;
        if (!v->IsConnected()) {
            continue;
        }
        Edge* leftEnclosingEdge;
        Edge* rightEnclosingEdge;
        FindEnclosingEdges(*v, activeEdges, &leftEnclosingEdge, &rightEnclosingEdge);
        for (Edge* e = v->last_edge_above_; e && e != leftEnclosingEdge;) {
            Edge* prev = e->prev_edge_above_ ? e->prev_edge_above_ : leftEnclosingEdge;
            activeEdges.Remove(e);
            bool leftOverlap  = prev && IsOverlapEdge(prev);
            bool rightOverlap = IsOverlapEdge(e);
            bool isOuterBoundary =
                e->type_ == EdgeType::OUTER && (!prev || prev->winding_ == 0 || e->winding_ == 0);
            if (prev) {
                e->winding_ -= prev->winding_;
            }
            if (leftOverlap && rightOverlap) {
                e->Disconnect();
            } else if (leftOverlap || rightOverlap) {
                Vertex*         prevVertex = e->winding_ < 0 ? e->bottom_ : e->top_;
                Vertex*         nextVertex = e->winding_ < 0 ? e->top_ : e->bottom_;
                SkeletonVertex* ssPrev     = prevVertex->skeleton_;
                if (!ssPrev) {
                    ssPrev = prevVertex->skeleton_ = alloc_->Make<SkeletonVertex>(prevVertex);
                }
                SkeletonVertex* ssNext = nextVertex->skeleton_;
                if (!ssNext) {
                    ssNext = nextVertex->skeleton_ = alloc_->Make<SkeletonVertex>(nextVertex);
                }
                SkeletonEdge* ssEdge = alloc_->Make<SkeletonEdge>(e, ssPrev, ssNext);
                *tail                = ssEdge;
                tail                 = &ssEdge->pending_next_;
                ssPrev->next_ = ssNext->prev_ = ssEdge;
                this->MakeEvent(ssEdge, &events);
                if (!isOuterBoundary) {
                    e->Disconnect();
                } else {
                    /*
                     * Ensure winding values match expected scale for the edge type. During merging
                     * of collinear edges in overlap regions, windings are summed and so could
                     * exceed the expected +/-1 for outer and +/-2 for inner that is used to fill
                     * properly during subsequent polygon generation.
                     */
                    e->winding_ = std::copysign(e->type_ == EdgeType::INNER ? 2 : 1, e->winding_);
                }
            }
            e = prev;
        }
        Edge* prev = leftEnclosingEdge;
        for (Edge* e = v->first_edge_below_; e; e = e->next_edge_below_) {
            if (prev) {
                e->winding_ += prev->winding_;
            }
            activeEdges.Insert(e, prev);
            prev = e;
        }
    }
    const bool complex = events.size_ != 0;
    while (Event* event = events.Pop()) {
        event->Apply(mesh, c, &events, this);
    }
    for (SkeletonEdge* edge = first; edge; edge = edge->pending_next_) {
        if (Edge* e = edge->edge_) {
            this->MakeConnectingEdge(edge->prev_->vertex_, edge->next_->vertex_, e->type_, c, 0);
        }
    }
    return complex;
}

/**
 * @brief Detect a change of orientation after offsetting a join.
 * @param prev Preceding node in traversal order.
 * @param next Following node in traversal order.
 * @param origEdge Boundary segment before displacement.
 * @param c Lexicographic sweep order.
 * @return True when the displaced seam reverses orientation.
 */
static bool Inversion(Vertex* prev, Vertex* next, Edge* origEdge, const Comparator& c) {
    if (!prev || !next) {
        return true;
    }
    int winding = c.SweepLt(prev->point_, next->point_) ? 1 : -1;
    return winding != origEdge->winding_;
}

/*
 * Stage 5d: Displace edges by half a pixel inward and outward along their normals. Intersect to
 * find new vertices, and set zero alpha on the exterior and one alpha on the interior. Build a
 * new antialiased mesh from those vertices.
 */

/**
 * @brief Intersect corresponding offsets without recalculating their common determinant.
 * @param previousInner Inward offset of the preceding edge.
 * @param inner Inward offset of the current edge.
 * @param previousOuter Parallel outward offset of the preceding edge.
 * @param outer Parallel outward offset of the current edge.
 * @param innerPoint Inward join position in device pixels.
 * @param outerPoint Outward join position in device pixels.
 * @return True if both offset pairs yield finite intersections.
 */
static bool IntersectOffsets(
    const Line& previousInner,
    const Line& inner,
    const Line& previousOuter,
    const Line& outer,
    FloatPoint& innerPoint,
    FloatPoint& outerPoint) {
    /*
     * The offset changes only the constant term. Keep both numerators in
     * their original order so narrowing and quarter-pixel ties are unchanged.
     */
    const double determinant = previousInner.a_ * inner.b_ - previousInner.b_ * inner.a_;
    if (determinant == 0.0) {
        return false;
    }
    const double scale = 1.0 / determinant;
    return previousInner.IntersectScaled(inner, scale, &innerPoint) &&
           previousOuter.IntersectScaled(outer, scale, &outerPoint);
}

/**
 * @brief Intersect half-pixel offsets to construct paired coverage vertices.
 * @param boundary Linked contour separating opposite fill states.
 * @param innerMesh Interior offset vertices.
 * @param c Lexicographic sweep order.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
void FeatherTriangulator::StrokeBoundary(
    EdgeList*         boundary,
    VertexList*       innerMesh,
    const Comparator& c) {
    /*
     * A boundary with fewer than 3 edges is degenerate.
     */
    if (!boundary->head_ || !boundary->head_->right_ || !boundary->head_->right_->right_) {
        return;
    }
    Edge*      prevEdge = boundary->tail_;
    Vertex*    prevV    = prevEdge->winding_ > 0 ? prevEdge->top_ : prevEdge->bottom_;
    FloatPoint prevNormal;
    GetEdgeNormal(prevEdge, &prevNormal);
    double radius = 0.5;
    Line   prevInner(prevEdge->line_);
    prevInner.c_ -= radius;
    Line prevOuter(prevEdge->line_);
    prevOuter.c_ += radius;
    VertexList innerVertices;
    VertexList outerVertices;
    bool       innerInversion = true;
    bool       outerInversion = true;
    for (Edge* e = boundary->head_; e != nullptr; e = e->right_) {
        Vertex*    v = e->winding_ > 0 ? e->top_ : e->bottom_;
        FloatPoint normal;
        GetEdgeNormal(e, &normal);
        Line inner(e->line_);
        inner.c_ -= radius;
        Line outer(e->line_);
        outer.c_ += radius;
        FloatPoint innerPoint, outerPoint;
        if (!prevEdge->line_.NearParallel(e->line_) &&
            IntersectOffsets(prevInner, inner, prevOuter, outer, innerPoint, outerPoint)) {
            float cosAngle = normal.Dot(prevNormal);
            if (cosAngle < -kCosMiterAngle) {
                Vertex* nextV = e->winding_ > 0 ? e->bottom_ : e->top_;
                /*
                 * This is a pointy vertex whose angle is smaller than the threshold; miter it.
                 */
                Line bisector(innerPoint, outerPoint);
                Line tangent(v->point_, v->point_ + FloatPoint::Make(bisector.a_, bisector.b_));
                if (tangent.a_ == 0 && tangent.b_ == 0) {
                    continue;
                }
                tangent.Normalize();
                Line innerTangent(tangent);
                Line outerTangent(tangent);
                innerTangent.c_ -= 0.5;
                outerTangent.c_ += 0.5;
                FloatPoint innerPoint1, innerPoint2, outerPoint1, outerPoint2;
                if (prevNormal.Cross(normal) > 0) {
                    /*
                     * Miter inner points
                     */
                    if (!innerTangent.Intersect(prevInner, &innerPoint1) ||
                        !innerTangent.Intersect(inner, &innerPoint2) ||
                        !outerTangent.Intersect(bisector, &outerPoint)) {
                        continue;
                    }
                    Line prevTangent(
                        prevV->point_,
                        prevV->point_ + FloatPoint::Make(prevOuter.a_, prevOuter.b_));
                    Line nextTangent(
                        nextV->point_, nextV->point_ + FloatPoint::Make(outer.a_, outer.b_));
                    if (prevTangent.Dist(outerPoint) > 0) {
                        bisector.Intersect(prevTangent, &outerPoint);
                    }
                    if (nextTangent.Dist(outerPoint) < 0) {
                        bisector.Intersect(nextTangent, &outerPoint);
                    }
                    outerPoint1 = outerPoint2 = outerPoint;
                } else {
                    /*
                     * Miter outer points
                     */
                    if (!outerTangent.Intersect(prevOuter, &outerPoint1) ||
                        !outerTangent.Intersect(outer, &outerPoint2)) {
                        continue;
                    }
                    Line prevTangent(
                        prevV->point_,
                        prevV->point_ + FloatPoint::Make(prevInner.a_, prevInner.b_));
                    Line nextTangent(
                        nextV->point_, nextV->point_ + FloatPoint::Make(inner.a_, inner.b_));
                    if (prevTangent.Dist(innerPoint) > 0) {
                        bisector.Intersect(prevTangent, &innerPoint);
                    }
                    if (nextTangent.Dist(innerPoint) < 0) {
                        bisector.Intersect(nextTangent, &innerPoint);
                    }
                    innerPoint1 = innerPoint2 = innerPoint;
                }
                if (!innerPoint1.IsFinite() || !innerPoint2.IsFinite() || !outerPoint1.IsFinite() ||
                    !outerPoint2.IsFinite()) {
                    continue;
                }
                Vertex* innerVertex1   = alloc_->Make<Vertex>(innerPoint1, 255);
                Vertex* innerVertex2   = alloc_->Make<Vertex>(innerPoint2, 255);
                Vertex* outerVertex1   = alloc_->Make<Vertex>(outerPoint1, 0);
                Vertex* outerVertex2   = alloc_->Make<Vertex>(outerPoint2, 0);
                innerVertex1->partner_ = outerVertex1;
                innerVertex2->partner_ = outerVertex2;
                outerVertex1->partner_ = innerVertex1;
                outerVertex2->partner_ = innerVertex2;
                if (innerInversion && !Inversion(innerVertices.tail_, innerVertex1, prevEdge, c)) {
                    innerInversion = false;
                }
                if (outerInversion && !Inversion(outerVertices.tail_, outerVertex1, prevEdge, c)) {
                    outerInversion = false;
                }
                innerVertices.Append(innerVertex1);
                innerVertices.Append(innerVertex2);
                outerVertices.Append(outerVertex1);
                outerVertices.Append(outerVertex2);
            } else {
                Vertex* innerVertex   = alloc_->Make<Vertex>(innerPoint, 255);
                Vertex* outerVertex   = alloc_->Make<Vertex>(outerPoint, 0);
                innerVertex->partner_ = outerVertex;
                outerVertex->partner_ = innerVertex;
                if (innerInversion && !Inversion(innerVertices.tail_, innerVertex, prevEdge, c)) {
                    innerInversion = false;
                }
                if (outerInversion && !Inversion(outerVertices.tail_, outerVertex, prevEdge, c)) {
                    outerInversion = false;
                }
                innerVertices.Append(innerVertex);
                outerVertices.Append(outerVertex);
            }
        }
        prevInner  = inner;
        prevOuter  = outer;
        prevV      = v;
        prevEdge   = e;
        prevNormal = normal;
    }
    if (innerInversion && !Inversion(innerVertices.tail_, innerVertices.head_, prevEdge, c)) {
        innerInversion = false;
    }
    if (outerInversion && !Inversion(outerVertices.tail_, outerVertices.head_, prevEdge, c)) {
        outerInversion = false;
    }
    /*
     * Outer edges get 1 winding, and inner edges get -2 winding. This ensures that the interior
     * is always filled (1 + -2 = -1 for normal cases, 1 + 2 = 3 for thin features where the
     * interior inverts).
     * For total inversion cases, the shape has now reversed handedness, so invert the winding
     * so it will be detected during CollapseOverlapRegions().
     */
    int innerWinding = innerInversion ? 2 : -2;
    int outerWinding = outerInversion ? -1 : 1;
    for (Vertex* v = innerVertices.head_; v && v->next_; v = v->next_) {
        this->MakeConnectingEdge(v, v->next_, EdgeType::INNER, c, innerWinding);
    }
    this->MakeConnectingEdge(
        innerVertices.tail_, innerVertices.head_, EdgeType::INNER, c, innerWinding);
    for (Vertex* v = outerVertices.head_; v && v->next_; v = v->next_) {
        this->MakeConnectingEdge(v, v->next_, EdgeType::OUTER, c, outerWinding);
    }
    this->MakeConnectingEdge(
        outerVertices.tail_, outerVertices.head_, EdgeType::OUTER, c, outerWinding);
    innerMesh->Append(innerVertices);
    outer_mesh_.Append(outerVertices);
}

/**
 * @brief Follow a connected sequence of boundary segments.
 * @param boundary Linked contour separating opposite fill states.
 * @param e Segment being processed.
 */
void FeatherTriangulator::ExtractBoundary(EdgeList* boundary, Edge* e) const {
    bool    down  = this->ApplyFillType(e->winding_);
    Vertex* start = down ? e->top_ : e->bottom_;
    do {
        e->winding_ = down ? 1 : -1;
        Edge* next;
        e->line_.Normalize();
        e->line_ = e->line_ * e->winding_;
        boundary->Append(e);
        if (down) {
            /*
             * Find outgoing edge, in clockwise order.
             */
            if ((next = e->next_edge_above_)) {
                down = false;
            } else if ((next = e->bottom_->last_edge_below_)) {
                down = true;
            } else if ((next = e->prev_edge_above_)) {
                down = false;
            }
        } else {
            /*
             * Find outgoing edge, in counter-clockwise order.
             */
            if ((next = e->prev_edge_below_)) {
                down = true;
            } else if ((next = e->top_->first_edge_above_)) {
                down = false;
            } else if ((next = e->next_edge_below_)) {
                down = true;
            }
        }
        e->Disconnect();
        e = next;
    } while (e && (down ? e->top_ : e->bottom_) != start);
}

/*
 * Stage 5b: Extract boundaries from mesh, simplify and stroke them into a new mesh.
 */

/**
 * @brief Trace all transitions between filled and unfilled faces.
 * @param inMesh Planarized input vertices.
 * @param innerVertices Destination of the inward offset.
 * @param c Lexicographic sweep order.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
void FeatherTriangulator::ExtractBoundaries(
    const VertexList& inMesh,
    VertexList*       innerVertices,
    const Comparator& c) {
    this->RemoveNonBoundaryEdges(inMesh);
    for (Vertex* v = inMesh.head_; v; v = v->next_) {
        while (v->first_edge_below_) {
            EdgeList boundary;
            this->ExtractBoundary(&boundary, v->first_edge_below_);
            this->SimplifyBoundary(&boundary, c);
            this->StrokeBoundary(&boundary, innerVertices, c);
        }
    }
}

/**
 * @brief Offset the selected boundaries and retessellate overlapping coverage regions.
 * @param mesh Vertex chain for the current pass.
 * @param c Lexicographic sweep order.
 * @return Arena-owned region list and a success flag distinguishing empty output from failure.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
std::tuple<Poly*, bool> FeatherTriangulator::Tessellate(
    const VertexList& mesh,
    const Comparator& c) {
    VertexList innerMesh;
    this->ExtractBoundaries(mesh, &innerMesh, c);
    int innerCount, outerCount;
    SortMesh(&innerMesh, c, innerCount);
    bool wasComplex = SortMesh(&outer_mesh_, c, outerCount);
    auto result     = this->Simplify(&innerMesh, c, innerCount);
    if (result == SimplifyResult::FAILED) {
        return {nullptr, false};
    }
    wasComplex = (SimplifyResult::FOUND_SELF_INTERSECTION == result) || wasComplex;
    result     = this->Simplify(&outer_mesh_, c, outerCount);
    if (result == SimplifyResult::FAILED) {
        return {nullptr, false};
    }
    wasComplex = (SimplifyResult::FOUND_SELF_INTERSECTION == result) || wasComplex;
    EventComparator eventLT(EventComparator::Op::LESS_THAN);
    EventComparator eventGT(EventComparator::Op::GREATER_THAN);
    wasComplex = this->CollapseOverlapRegions(&innerMesh, c, eventLT) || wasComplex;
    wasComplex = this->CollapseOverlapRegions(&outer_mesh_, c, eventGT) || wasComplex;
    if (wasComplex) {
        VertexList aaMesh;
        this->ConnectPartners(&outer_mesh_, c);
        this->ConnectPartners(&innerMesh, c);
        const int combinedCount = MergeOffsets(innerMesh, outer_mesh_, aaMesh, c);
        result                  = this->Simplify(&aaMesh, c, combinedCount);
        if (result == SimplifyResult::FAILED) {
            return {nullptr, false};
        }
        return this->Triangulator::Tessellate(aaMesh, c);
    } else {
        return this->Triangulator::Tessellate(innerMesh, c);
    }
}

/**
 * @brief Emit interior and feather geometry with byte coverage.
 * @param polys Head of the winding regions or null for empty geometry.
 * @param stream Borrowed destination for ordered triangles.
 * @return Vertex count, zero for empty output or a negative value on overflow.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
int FeatherTriangulator::PolysToAATriangles(Poly* polys, const TriangleStream& stream) const {
    std::int64_t count64 = CountPoints(polys, ContourPathFillType::WINDING);
    /*
     * Count the points from the outer mesh.
     */
    for (Vertex* v = outer_mesh_.head_; v; v = v->next_) {
        for (Edge* e = v->first_edge_below_; e; e = e->next_edge_below_) {
            count64 += 6;
        }
    }
    if (count64 == 0) {
        return 0;
    }
    if (count64 < 0 || count64 > 3 * 1024 * 1024) {
        return -1;
    }
    const auto start = stream.output_.size();
    stream.Reserve(count64 / 3);
    this->PolysToTriangles(polys, ContourPathFillType::WINDING, stream);
    /*
     * Emit the triangles from the outer mesh.
     */
    for (Vertex* v = outer_mesh_.head_; v; v = v->next_) {
        for (Edge* e = v->first_edge_below_; e; e = e->next_edge_below_) {
            Vertex* v0 = e->top_;
            Vertex* v1 = e->bottom_;
            Vertex* v2 = e->bottom_->partner_;
            Vertex* v3 = e->top_->partner_;
            this->EmitTriangle(v0, v1, v2, 0, stream);
            this->EmitTriangle(v0, v2, v3, 0, stream);
        }
    }
    return static_cast<int>(stream.output_.size() - start) * 3;
}

}
