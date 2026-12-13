/**
 * @file triangulator.cc
 * @brief Split crossings and emit triangles from winding-selected polygons.
 */

/*
 * Copyright 2015 Google Inc.
 * Adapted from the Ganesh triangulators in Skia m144 under the BSD license in LICENSE.
 */

#include "triangulator.h"
#include "comparator.h"
#include "edge-list.h"
#include "poly.h"
#include "vertex-list.h"
#include "quadratic.h"

namespace XOS::Picasso::Xpu::Detail::Mesh {

using Picasso::Detail::Boolean::ContourPathVerb;
using Picasso::Detail::Boolean::ContourReader;
namespace FloatPointPriv = Picasso::Detail::Boolean::FloatPointPriv;
using EdgeType           = Triangulator::EdgeType;
using Vertex             = Triangulator::Vertex;
using VertexList         = Triangulator::VertexList;
using Line               = Triangulator::Line;
using Edge               = Triangulator::Edge;
using EdgeList           = Triangulator::EdgeList;
using Poly               = Triangulator::Poly;
using MonotonePolygon    = Triangulator::MonotonePolygon;
using Comparator         = Triangulator::Comparator;

/**
 * @brief Link an intrusive node between the supplied neighbors.
 * @param t Node whose membership changes.
 * @param prev Preceding node in traversal order.
 * @param next Following node in traversal order.
 * @param head First linked node.
 * @param tail Final linked node.
 */
template <class T, T* T::* Prev, T* T::* Next>
static void ListInsert(T* t, T* prev, T* next, T** head, T** tail) {
    t->*Prev = prev;
    t->*Next = next;
    if (prev) {
        prev->*Next = t;
    } else if (head) {
        *head = t;
    }
    if (next) {
        next->*Prev = t;
    } else if (tail) {
        *tail = t;
    }
}

/**
 * @brief Detach an intrusive node and repair both neighbors.
 * @param t Node whose membership changes.
 * @param head First linked node.
 * @param tail Final linked node.
 */
template <class T, T* T::* Prev, T* T::* Next>
static void ListRemove(T* t, T** head, T** tail) {
    if (t->*Prev) {
        t->*Prev->*Next = t->*Next;
    } else if (head) {
        *head = t->*Next;
    }
    if (t->*Next) {
        t->*Next->*Prev = t->*Prev;
    } else if (tail) {
        *tail = t->*Prev;
    }
    t->*Prev = t->*Next = nullptr;
}

using CompareFunc = bool (*)(const FloatPoint& a, const FloatPoint& b);

/**
 * @brief Order positions by x with a secondary vertical comparison.
 * @param a First comparison operand.
 * @param b Second comparison operand.
 * @return True for strict horizontal sweep order.
 */
static bool SweepLtHoriz(const FloatPoint& a, const FloatPoint& b) {
    return a.x_ < b.x_ || (a.x_ == b.x_ && a.y_ > b.y_);
}

/**
 * @brief Order positions by y with a secondary horizontal comparison.
 * @param a First comparison operand.
 * @param b Second comparison operand.
 * @return True for strict vertical sweep order.
 */
static bool SweepLtVert(const FloatPoint& a, const FloatPoint& b) {
    return a.y_ < b.y_ || (a.y_ == b.y_ && a.x_ < b.x_);
}

/**
 * @brief Test strict lexicographic order along the sweep axis.
 * @param a First comparison operand.
 * @param b Second comparison operand.
 * @return True if the first point precedes the second in sweep order.
 */
bool Triangulator::Comparator::SweepLt(const FloatPoint& a, const FloatPoint& b) const {
    return direction_ == Direction::HORIZONTAL ? SweepLtHoriz(a, b) : SweepLtVert(a, b);
}

/**
 * @brief Splice a node into the ordered chain.
 * @param v Vertex at the current sweep position.
 * @param prev Preceding node in traversal order.
 * @param next Following node in traversal order.
 */
void Triangulator::VertexList::Insert(Vertex* v, Vertex* prev, Vertex* next) {
    ListInsert<Vertex, &Vertex::prev_, &Vertex::next_>(v, prev, next, &head_, &tail_);
}

/**
 * @brief Unlink a node while retaining its arena storage.
 * @param v Vertex at the current sweep position.
 */
void Triangulator::VertexList::Remove(Vertex* v) {
    ListRemove<Vertex, &Vertex::prev_, &Vertex::next_>(v, &head_, &tail_);
}

/*
 * Round to nearest quarter-pixel. This is used for screenspace tessellation.
 */

/**
 * @brief Snap a device coordinate to the quarter-pixel lattice.
 * @param p Device position in pixels.
 */
static inline void Round(FloatPoint* p) {
    p->x_ = std::floor(double(p->x_) * 4.0 + 0.5) * 0.25f;
    p->y_ = std::floor(double(p->y_) * 4.0 + 0.5) * 0.25f;
}

/**
 * @brief Narrow a computed coordinate while bounding extreme magnitudes.
 * @param d Coordinate before narrowing.
 * @return Bounded binary32 coordinate.
 */
static inline float DoubleToClampedScalar(double d) {
    /*
     * Clamps large values to what's finitely representable when cast back to a float.
     */

    /**
     * @brief Saturation bound for intersection coordinates.
     */
    static const double kMaxLimit = (double)std::numeric_limits<float>::max();
    /*
     * It's not perfect, but using a value larger than float_min helps protect from denormalized
     * values and ill-conditions in intermediate calculations on coordinates.
     */

    /**
     * @brief Magnitude below which coordinates snap to zero.
     */
    static const double kNearZeroLimit = 16 * (double)std::numeric_limits<float>::min();
    if (std::abs(d) < kNearZeroLimit) {
        d = 0.f;
    }
    return static_cast<float>(std::max(-kMaxLimit, std::min(d, kMaxLimit)));
}

/**
 * @brief Solve for a common point of the two primitives.
 * @param other Second primitive in the comparison.
 * @param point Intersection position in device pixels.
 * @return True for a finite intersection.
 */
bool Triangulator::Line::Intersect(const Line& other, FloatPoint* point) const {
    double denom = a_ * other.b_ - b_ * other.a_;
    if (denom == 0.0) {
        return false;
    }
    return IntersectScaled(other, 1.0 / denom, point);
}

/**
 * @brief Evaluate a line intersection with an already validated reciprocal determinant.
 * @param other Second supporting line.
 * @param scale Reciprocal of the nonzero determinant of the two normals.
 * @param point Output point rounded to the coverage lattice.
 * @return True for a finite result.
 */
bool Triangulator::Line::IntersectScaled(const Line& other, double scale, FloatPoint* point) const {
    point->x_ = DoubleToClampedScalar((b_ * other.c_ - other.b_ * c_) * scale);
    point->y_ = DoubleToClampedScalar((other.a_ * c_ - a_ * other.c_) * scale);
    Round(point);
    return point->IsFinite();
}

/*
 * If the edge's vertices differ by many orders of magnitude, the computed line equation can have
 * significant error in its distance and intersection tests. To avoid this, we recursively subdivide
 * long edges and effectively perform a binary search to perform a more accurate intersection test.
 */

/**
 * @brief Detect an unstable line intersection requiring subdivision.
 * @param p0 First endpoint in device pixels.
 * @param p1 Second control position in device pixels.
 * @return True when the endpoint exponents require subdivision.
 */
static bool EdgeLineNeedsRecursion(const FloatPoint& p0, const FloatPoint& p1) {
    /*
     * Clamping negative exponents to zero makes recursion impossible below
     * 2^21. Device-space paths normally stay within this exact bound.
     */
    constexpr float kLimit = 0x1p21f;
    if (std::abs(p0.x_) < kLimit && std::abs(p1.x_) < kLimit && std::abs(p0.y_) < kLimit &&
        std::abs(p1.y_) < kLimit) {
        return false;
    }
    /*
     * ilogbf(0) returns an implementation-defined constant, but we are choosing to saturate
     * negative exponents to 0 for comparisons sake. We're only trying to recurse on lines with
     * very large coordinates.
     */
    int expDiffX = std::abs(
        (std::abs(p0.x_) < 1.f ? 0 : std::ilogbf(p0.x_)) -
        (std::abs(p1.x_) < 1.f ? 0 : std::ilogbf(p1.x_)));
    int expDiffY = std::abs(
        (std::abs(p0.y_) < 1.f ? 0 : std::ilogbf(p0.y_)) -
        (std::abs(p1.y_) < 1.f ? 0 : std::ilogbf(p1.y_)));
    /*
     * Differ by more than 2^20, or roughly a factor of one million.
     */
    return expDiffX > 20 || expDiffY > 20;
}

/**
 * @brief Refine a segment intersection by subdividing ill-conditioned intervals.
 * @param u First segment.
 * @param u0 Start of the first interval.
 * @param u1 End of the first interval.
 * @param v Second segment.
 * @param v0 Start of the second interval.
 * @param v1 End of the second interval.
 * @param p Output intersection in device pixels.
 * @param s Intersection parameter on the first segment.
 * @param t Parameter along the curve or second segment.
 * @return True when both segment parameters lie inside their intervals.
 */
static bool RecursiveEdgeIntersect(
    const Line& u,
    FloatPoint  u0,
    FloatPoint  u1,
    const Line& v,
    FloatPoint  v0,
    FloatPoint  v1,
    FloatPoint* p,
    double*     s,
    double*     t) {
    /*
     * First check if the bounding boxes of [u0,u1] intersects [v0,v1]. If they do not, then the
     * two line segments cannot intersect in their domain (even if the lines themselves might).
     * - don't use FloatRect::intersect since the vertices aren't sorted and horiz/vertical lines
     * appear as empty rects, which then never "intersect" according to FloatRect.
     */
    if (std::min(u0.x_, u1.x_) > std::max(v0.x_, v1.x_) ||
        std::max(u0.x_, u1.x_) < std::min(v0.x_, v1.x_) ||
        std::min(u0.y_, u1.y_) > std::max(v0.y_, v1.y_) ||
        std::max(u0.y_, u1.y_) < std::min(v0.y_, v1.y_)) {
        return false;
    }
    /*
     * Compute intersection based on current segment vertices; if an intersection is found but the
     * vertices differ too much in magnitude, we recurse using the midpoint of the segment to
     * reject false positives. We don't currently try to avoid false negatives (e.g. large magnitude
     * line reports no intersection but there is one).
     */
    double denom = u.a_ * v.b_ - u.b_ * v.a_;
    if (denom == 0.0) {
        return false;
    }
    double dx     = static_cast<double>(v0.x_) - u0.x_;
    double dy     = static_cast<double>(v0.y_) - u0.y_;
    double sNumer = dy * v.b_ + dx * v.a_;
    double tNumer = dy * u.b_ + dx * u.a_;
    /*
     * If (sNumer / denom) or (tNumer / denom) is not in [0..1], exit early.
     * This saves us doing the divide below unless absolutely necessary.
     */
    if (denom > 0.0 ? (sNumer < 0.0 || sNumer > denom || tNumer < 0.0 || tNumer > denom)
                    : (sNumer > 0.0 || sNumer < denom || tNumer > 0.0 || tNumer < denom)) {
        return false;
    }
    *s                     = sNumer / denom;
    *t                     = tNumer / denom;
    const bool uNeedsSplit = EdgeLineNeedsRecursion(u0, u1);
    const bool vNeedsSplit = EdgeLineNeedsRecursion(v0, v1);
    if (!uNeedsSplit && !vNeedsSplit) {
        p->x_ = DoubleToClampedScalar(u0.x_ - (*s) * u.b_);
        p->y_ = DoubleToClampedScalar(u0.y_ + (*s) * u.a_);
        return true;
    } else {
        double sScale = 1.0, sShift = 0.0;
        double tScale = 1.0, tShift = 0.0;
        if (uNeedsSplit) {
            FloatPoint uM = {
                (float)(0.5 * u0.x_ + 0.5 * u1.x_), (float)(0.5 * u0.y_ + 0.5 * u1.y_)};
            sScale = 0.5;
            if (*s >= 0.5) {
                u0     = uM;
                sShift = 0.5;
            } else {
                u1 = uM;
            }
        }
        if (vNeedsSplit) {
            FloatPoint vM = {
                (float)(0.5 * v0.x_ + 0.5 * v1.x_), (float)(0.5 * v0.y_ + 0.5 * v1.y_)};
            tScale = 0.5;
            if (*t >= 0.5) {
                v0     = vM;
                tShift = 0.5;
            } else {
                v1 = vM;
            }
        }
        /*
         * Just recompute both lines, even if only one was split; we're already in a slow path.
         */
        if (RecursiveEdgeIntersect(Line(u0, u1), u0, u1, Line(v0, v1), v0, v1, p, s, t)) {
            /*
             * Adjust s and t back to full range
             */
            *s = sScale * (*s) + sShift;
            *t = tScale * (*t) + tShift;
            return true;
        } else {
            /*
             * False positive
             */
            return false;
        }
    }
}

/**
 * @brief Interpolate coverage at a segment parameter in double precision.
 * @param start First endpoint.
 * @param end Second endpoint.
 * @param t Fraction along the segment.
 * @return Unrounded coverage for comparison with another segment.
 */
static double InterpolateCoverage(const Vertex* start, const Vertex* end, double t) noexcept {
    return (1.0 - t) * start->alpha_ + t * end->alpha_;
}

/**
 * @brief Intersect two offset connectors without building sweep adjacency.
 * @param first First endpoint with a live offset partner.
 * @param second Second endpoint with a live offset partner.
 * @param point Intersection in device pixels on success.
 * @param alpha Interpolated coverage on success.
 * @return True when two distinct connectors intersect within both segments.
 */
bool Triangulator::Edge::IntersectConnectors(
    Vertex*       first,
    Vertex*       second,
    FloatPoint&   point,
    std::uint8_t& alpha) {
    Vertex* a = first->partner_;
    Vertex* b = second->partner_;
    if (first == second || a == b || first == b || a == second) {
        return false;
    }
    double s, t;
    if (!RecursiveEdgeIntersect(
            Line(first, a),
            first->point_,
            a->point_,
            Line(second, b),
            second->point_,
            b->point_,
            &point,
            &s,
            &t)) {
        return false;
    }
    alpha = std::max(InterpolateCoverage(first, a, s), InterpolateCoverage(second, b, t));
    return true;
}

/**
 * @brief Intersect adjacent edges after the sweep has rejected shared starts and ends.
 * @pre Both edges have live endpoints, distinct starts and distinct ends.
 * @param other Second primitive in the comparison.
 * @param p Output intersection in device pixels.
 * @param alpha Coverage in the range zero to 255.
 * @return True for a finite intersection.
 */
bool Triangulator::Edge::IntersectAdjacent(const Edge& other, FloatPoint& p, std::uint8_t& alpha)
    const {
    if (top_ == other.bottom_ || bottom_ == other.top_) {
        return false;
    }
    double     s, t;
    const bool intersects = RecursiveEdgeIntersect(
        line_,
        top_->point_,
        bottom_->point_,
        other.line_,
        other.top_->point_,
        other.bottom_->point_,
        &p,
        &s,
        &t);
    if (!intersects) {
        return false;
    }
    /*
     * An inner boundary pins the join to full coverage. Two outer edges
     * are transparent. Otherwise keep the larger interpolated coverage.
     */
    if (type_ == EdgeType::INNER || other.type_ == EdgeType::INNER) {
        alpha = 255;
    } else if (type_ == EdgeType::OUTER && other.type_ == EdgeType::OUTER) {
        alpha = 0;
    } else {
        alpha = std::max(
            InterpolateCoverage(top_, bottom_, s),
            InterpolateCoverage(other.top_, other.bottom_, t));
    }
    return true;
}

/**
 * @brief Splice a node into the ordered chain.
 * @param edge Segment being processed.
 * @param prev Preceding node in traversal order.
 * @param next Following node in traversal order.
 */
void Triangulator::EdgeList::Insert(Edge* edge, Edge* prev, Edge* next) {
    ListInsert<Edge, &Edge::left_, &Edge::right_>(edge, prev, next, &head_, &tail_);
}

/**
 * @brief Unlink a node while retaining its arena storage.
 * @param edge Segment being processed.
 * @return True when the edge was linked.
 */
bool Triangulator::EdgeList::Remove(Edge* edge) {
    if (!this->Contains(edge)) {
        return false;
    }
    ListRemove<Edge, &Edge::left_, &Edge::right_>(edge, &head_, &tail_);
    return true;
}

/**
 * @brief Extend a monotone chain or begin a partner region at a split.
 * @param edge Segment being processed.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
void Triangulator::MonotonePolygon::AddEdge(ChainEdge* edge) {
    /*
     * Edges are appended once on each side. The terminal link was cleared by
     * the edge constructor and needs no write until a successor arrives.
     */
    if (side_ == Side::RIGHT) {
        last_edge_->right_poly_next_ = edge;
        edge->used_in_right_poly_    = true;
    } else {
        last_edge_->left_poly_next_ = edge;
        edge->used_in_left_poly_    = true;
    }
    last_edge_ = edge;
}

/**
 * @brief Remove convex ears in monotone chain order.
 * @param monotonePoly Chain ready for triangulation.
 * @param data Borrowed triangle destination and viewport mapping.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
void Triangulator::EmitMonotonePolygon(
    const MonotonePolygon* monotonePoly,
    const TriangleStream&  data) const {
    ChainEdge* e = monotonePoly->first_edge_;
    /*
     * A two-edge chain is already a triangle. Preserve the same corner order
     * as the prepend/append walk, including the winding correction at emission.
     */
    const bool right  = monotonePoly->side_ == Side::RIGHT;
    ChainEdge* second = right ? e->right_poly_next_ : e->left_poly_next_;
    if (!second) {
        return;
    }
    if (second == monotonePoly->last_edge_ && e->top_ != second->bottom_) {
        Vertex* first = right ? e->top_ : second->bottom_;
        Vertex* last  = right ? second->bottom_ : e->top_;
        return EmitTriangle(first, e->bottom_, last, monotonePoly->winding_, data);
    }
    VertexList vertices;
    vertices.Append(e->top_);
    int count = 1;
    while (e != nullptr) {
        if (Side::RIGHT == monotonePoly->side_) {
            vertices.Append(e->bottom_);
            e = e->right_poly_next_;
        } else {
            vertices.Prepend(e->bottom_);
            e = e->left_poly_next_;
        }
        count++;
    }
    Vertex* first = vertices.head_;
    Vertex* v     = first->next_;
    while (v != vertices.tail_) {
        Vertex* prev = v->prev_;
        Vertex* curr = v;
        Vertex* next = v->next_;
        if (count == 3) {
            return this->EmitTriangle(prev, curr, next, monotonePoly->winding_, data);
        }
        double ax = static_cast<double>(curr->point_.x_) - prev->point_.x_;
        double ay = static_cast<double>(curr->point_.y_) - prev->point_.y_;
        double bx = static_cast<double>(next->point_.x_) - curr->point_.x_;
        double by = static_cast<double>(next->point_.y_) - curr->point_.y_;
        if (ax * by - ay * bx >= 0.0) {
            this->EmitTriangle(prev, curr, next, monotonePoly->winding_, data);
            v->prev_->next_ = v->next_;
            v->next_->prev_ = v->prev_;
            count--;
            if (v->prev_ == first) {
                v = v->next_;
            } else {
                v = v->prev_;
            }
        } else {
            v = v->next_;
        }
    }
    return;
}

/**
 * @brief Write a triangle with winding-correct vertex order and coverage.
 * @param prev Preceding node in traversal order.
 * @param curr Current corner of the triangle.
 * @param next Following node in traversal order.
 * @param winding Signed crossing count.
 * @param data Borrowed triangle destination and viewport mapping.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
void Triangulator::EmitTriangle(
    Vertex*               prev,
    Vertex*               curr,
    Vertex*               next,
    int                   winding,
    const TriangleStream& data) const {
    if (winding > 0) {
        /*
         * Ensure our triangles always wind in the same direction as if the path had been
         * triangulated as a simple fan (a la red book).
         */
        std::swap(prev, next);
    }
    const auto  coverage = emit_coverage_
                               ? (std::uint32_t(prev->alpha_) | std::uint32_t(curr->alpha_) << 8 |
                                 std::uint32_t(next->alpha_) * 0x01010000u)
                               : 0xffffffffu;
    const Point a{prev->point_.x_, prev->point_.y_};
    const Point b{curr->point_.x_, curr->point_.y_};
    const Point d{next->point_.x_, next->point_.y_};
    data.Emit(a, b, d, d, coverage);
}

/**
 * @brief Initialize winding region assembled from adjacent monotone chains.
 * @param v Vertex at the current sweep position.
 * @param winding Signed crossing count.
 */
Triangulator::Poly::Poly(Vertex* v, int winding)
    : first_vertex_(v),
      head_(nullptr),
      tail_(nullptr),
      next_(nullptr),
      partner_(nullptr),
      winding_(winding),
      count_(0) {
}

/**
 * @brief Extend a monotone chain or begin a partner region at a split.
 * @param e Segment being processed.
 * @param side Polygon chain selected by the sweep.
 * @param tri Sweep owning the graph arena.
 * @return Region to continue after the insertion.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
Poly* Triangulator::Poly::AddEdge(ChainEdge* e, Side side, Triangulator* tri) {
    Poly* partner = partner_;
    Poly* poly    = this;
    if (side == Side::RIGHT) {
        if (e->used_in_right_poly_) {
            return this;
        }
    } else {
        if (e->used_in_left_poly_) {
            return this;
        }
    }
    if (partner) {
        partner_ = partner->partner_ = nullptr;
    }
    if (!tail_) {
        head_ = tail_ = tri->AllocateMonotonePolygon(e, side, winding_);
        count_ += 2;
    } else if (e->bottom_ == tail_->last_edge_->bottom_) {
        return poly;
    } else if (side == tail_->side_) {
        tail_->AddEdge(e);
        count_++;
    } else {
        e = tri->alloc_->Make<ChainEdge>(
            tail_->last_edge_->bottom_, e->bottom_, 1, EdgeType::INNER);
        tail_->AddEdge(e);
        count_++;
        if (partner) {
            partner->AddEdge(e, side, tri);
            poly = partner;
        } else {
            MonotonePolygon* m = tri->AllocateMonotonePolygon(e, side, winding_);
            tail_->next_       = m;
            tail_              = m;
        }
    }
    return poly;
}

/**
 * @brief Emit the monotone chains belonging to a winding region.
 * @param poly Current winding region.
 * @param data Borrowed triangle destination and viewport mapping.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
void Triangulator::EmitPoly(const Poly* poly, const TriangleStream& data) const {
    if (poly->count_ < 3) {
        return;
    }
    for (MonotonePolygon* m = poly->head_; m != nullptr; m = m->next_) {
        this->EmitMonotonePolygon(m, data);
    }
    return;
}

/**
 * @brief Test whether the two positions coincide at mesh precision.
 * @param a First comparison operand.
 * @param b Second comparison operand.
 * @return True when the two positions coincide at mesh precision.
 */
static bool Coincident(const FloatPoint& a, const FloatPoint& b) {
    return a == b;
}

/**
 * @brief Start a winding region at the current sweep vertex.
 * @param head First linked node.
 * @param v Vertex at the current sweep position.
 * @param winding Signed crossing count.
 * @return Arena-owned region.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
Poly* Triangulator::MakePoly(Poly** head, Vertex* v, int winding) const {
    Poly* poly  = alloc_->Make<Poly>(v, winding);
    poly->next_ = *head;
    *head       = poly;
    return poly;
}

/**
 * @brief Store a device point in contour traversal order.
 * @param p Device position in pixels.
 * @param contour Destination vertex chain.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
void Triangulator::AppendPointToContour(const FloatPoint& p, VertexList* contour) const {
    Vertex* v = alloc_->Make<Vertex>(p, 255);
    contour->Append(v);
}

/**
 * @brief Measure the squared deviation from a quadratic chord.
 * @param pts Control points in device coordinates.
 * @param t Parameter along the curve or second segment.
 * @param u Second curve parameter.
 * @return Squared error in device pixels.
 */
static float QuadErrorAt(const FloatPoint pts[3], float t, float u) {
    Quadratic  quad(pts);
    FloatPoint p0  = (quad.Eval(t - 0.5f * u));
    FloatPoint mid = (quad.Eval(t));
    FloatPoint p1  = (quad.Eval(t + 0.5f * u));
    if (!p0.IsFinite() || !mid.IsFinite() || !p1.IsFinite()) {
        return 0;
    }
    return FloatPointPriv::DistanceToLineSegmentBetweenSqd(mid, p0, p1);
}

/**
 * @brief Subdivide a quadratic until its chord error satisfies the device tolerance.
 * @param pts Control points in device coordinates.
 * @param toleranceSqd Squared chord tolerance in device pixels.
 * @param contour Destination vertex chain.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
void Triangulator::AppendQuadraticToContour(
    const FloatPoint pts[3],
    float            toleranceSqd,
    VertexList*      contour) const {
    Quadratic  quad(pts);
    FloatPoint aa      = quad.a_ * quad.a_;
    float      denom   = 2.0f * (aa[0] + aa[1]);
    FloatPoint ab      = quad.a_ * quad.b_;
    float      t       = denom ? (-ab[0] - ab[1]) / denom : 0.0f;
    int        nPoints = 1;
    float      u       = 1.0f;
    /*
     * Test possible subdivision values only at the point of maximum curvature.
     * If it passes the flatness metric there, it'll pass everywhere.
     */
    while (nPoints < kCurveLimit) {
        u = 1.0f / nPoints;
        if (QuadErrorAt(pts, t, u) < toleranceSqd) {
            break;
        }
        nPoints++;
    }
    for (int j = 1; j <= nPoints; j++) {
        this->AppendPointToContour((quad.Eval(j * u)), contour);
    }
}

/**
 * @brief Recursively bisect a cubic within its remaining subdivision budget.
 * @param p0 First endpoint in device pixels.
 * @param p1 Second control position in device pixels.
 * @param p2 Third control position in device pixels.
 * @param p3 Final endpoint in device pixels.
 * @param tolSqd Squared chord tolerance in device pixels.
 * @param contour Destination vertex chain.
 * @param pointsLeft Remaining subdivision budget.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
void Triangulator::GenerateCubicPoints(
    const FloatPoint& p0,
    const FloatPoint& p1,
    const FloatPoint& p2,
    const FloatPoint& p3,
    float             tolSqd,
    VertexList*       contour,
    int               pointsLeft) const {
    float d1 = FloatPointPriv::DistanceToLineSegmentBetweenSqd(p1, p0, p3);
    float d2 = FloatPointPriv::DistanceToLineSegmentBetweenSqd(p2, p0, p3);
    if (pointsLeft < 2 || (d1 < tolSqd && d2 < tolSqd) ||
        !(std::isfinite(d1) && std::isfinite(d2))) {
        this->AppendPointToContour(p3, contour);
        return;
    }
    const FloatPoint q[] = {
        {Midpoint(p0.x_, p1.x_), Midpoint(p0.y_, p1.y_)},
        {Midpoint(p1.x_, p2.x_), Midpoint(p1.y_, p2.y_)},
        {Midpoint(p2.x_, p3.x_), Midpoint(p2.y_, p3.y_)}
    };
    const FloatPoint r[] = {
        {Midpoint(q[0].x_, q[1].x_), Midpoint(q[0].y_, q[1].y_)},
        {Midpoint(q[1].x_, q[2].x_), Midpoint(q[1].y_, q[2].y_)}
    };
    const FloatPoint s = {Midpoint(r[0].x_, r[1].x_), Midpoint(r[0].y_, r[1].y_)};
    pointsLeft >>= 1;
    this->GenerateCubicPoints(p0, q[0], r[0], s, tolSqd, contour, pointsLeft);
    this->GenerateCubicPoints(s, r[1], q[2], p3, tolSqd, contour, pointsLeft);
}

/*
 * Stage 1: convert the input path to a set of linear contours (linked list of Vertices).
 */

/**
 * @brief Flatten input verbs into device-space vertex lists.
 * @param tolerance Maximum chord error in device pixels.
 * @param clipBounds Device bounds for inverse fills.
 * @param contours Array of per-contour vertex chains.
 * @param isLinear Output flag cleared when a curve requires subdivision.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
void Triangulator::PathToContours(
    float            tolerance,
    const FloatRect& clipBounds,
    VertexList*      contours,
    bool*            isLinear) const {
    float toleranceSqd  = tolerance * tolerance;
    *isLinear           = true;
    VertexList* contour = contours;
    if (path_.IsInverseFillType()) {
        const std::array<FloatPoint, 4> quad = clipBounds.ToQuad();
        for (int i = 3; i >= 0; i--) {
            this->AppendPointToContour(quad[i], contours);
        }
        contour++;
    }
    ContourReader iter(path_, false);
    while (auto rec = iter.Next()) {
        std::span<const FloatPoint> pts = rec->points_;
        switch (rec->verb_) {
        case ContourPathVerb::CONIC: throw std::invalid_argument("Unsupported rational conic");
        case ContourPathVerb::MOVE:
            if (contour->head_) {
                contour++;
            }
            this->AppendPointToContour(pts[0], contour);
            break;
        case ContourPathVerb::LINE: {
            this->AppendPointToContour(pts[1], contour);
            break;
        }
        case ContourPathVerb::QUAD: {
            *isLinear = false;
            if (toleranceSqd == 0) {
                this->AppendPointToContour(pts[2], contour);
                break;
            }
            this->AppendQuadraticToContour(pts.data(), toleranceSqd, contour);
            break;
        }
        case ContourPathVerb::CUBIC: {
            *isLinear = false;
            if (toleranceSqd == 0) {
                this->AppendPointToContour(pts[3], contour);
                break;
            }
            int pointsLeft = CubicPointCount(pts.data(), tolerance);
            this->GenerateCubicPoints(
                pts[0], pts[1], pts[2], pts[3], toleranceSqd, contour, pointsLeft);
            break;
        }
        case ContourPathVerb::CLOSE: break;
        }
    }
}

/**
 * @brief Test the selected side of a filled boundary.
 * @param fillType Interior convention.
 * @param winding Signed crossing count.
 * @return True when this winding contributes to the fill.
 */
static inline bool SelectInterior(ContourPathFillType fillType, int winding) {
    switch (fillType) {
    case ContourPathFillType::WINDING:          return winding != 0;
    case ContourPathFillType::EVEN_ODD:         return (winding & 1) != 0;
    case ContourPathFillType::INVERSE_WINDING:  return winding == 1;
    case ContourPathFillType::INVERSE_EVEN_ODD: return (winding & 1) == 1;
    default:                                    return false;
    }
}

/**
 * @brief Test the accumulated winding against the requested interior rule.
 * @param winding Signed crossing count.
 * @return True for a filled winding level.
 */
bool Triangulator::ApplyFillType(int winding) const {
    return SelectInterior(path_.GetFillType(), winding);
}

/**
 * @brief Test the selected side of a filled boundary.
 * @param fillType Interior convention.
 * @param poly Current winding region.
 * @return True when this winding contributes to the fill.
 */
static inline bool SelectInterior(ContourPathFillType fillType, Poly* poly) {
    return poly && SelectInterior(fillType, poly->winding_);
}

/**
 * @brief Start a new chain in the sweep arena.
 * @param edge Segment being processed.
 * @param side Polygon chain selected by the sweep.
 * @param winding Signed crossing count.
 * @return Arena-owned monotone chain.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
MonotonePolygon* Triangulator::AllocateMonotonePolygon(ChainEdge* edge, Side side, int winding) {
    return alloc_->Make<MonotonePolygon>(edge, side, winding);
}

/**
 * @brief Construct a segment in the sweep arena and update the edge budget.
 * @param top Earlier endpoint.
 * @param bottom Later endpoint.
 * @param winding Signed crossing count.
 * @param type Role of the segment in the mesh.
 * @return Arena-owned segment.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
Edge* Triangulator::AllocateEdge(Vertex* top, Vertex* bottom, int winding, EdgeType type) {
    ++num_edges_;
    return alloc_->Make<Edge>(top, bottom, winding, type);
}

/**
 * @brief Connect two different points and maintain incident edge order.
 * @param prev Preceding node in traversal order.
 * @param next Following node in traversal order.
 * @param type Role of the segment in the mesh.
 * @param c Lexicographic sweep order.
 * @return Arena-owned segment or null for coincident endpoints.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
Edge* Triangulator::MakeEdge(Vertex* prev, Vertex* next, EdgeType type, const Comparator& c) {
    int     winding = c.SweepLt(prev->point_, next->point_) ? 1 : -1;
    Vertex* top     = winding < 0 ? next : prev;
    Vertex* bottom  = winding < 0 ? prev : next;
    return this->AllocateEdge(top, bottom, winding, type);
}

/**
 * @brief Splice a node into the ordered chain.
 * @param edge Segment being processed.
 * @param prev Preceding node in traversal order.
 * @return True when the insertion preserves the active order.
 */
bool EdgeList::Insert(Edge* edge, Edge* prev) {
    if (this->Contains(edge)) {
        return false;
    }
    Edge* next = prev ? prev->right_ : head_;
    this->Insert(edge, prev, next);
    return true;
}

/**
 * @brief Locate the nearest active segments on either side of a vertex.
 * @param v Vertex at the current sweep position.
 * @param edges Ordered active segments.
 * @param left Segment on the left side of the interval.
 * @param right Segment on the right side of the interval.
 */
void Triangulator::FindEnclosingEdges(
    const Vertex&   v,
    const EdgeList& edges,
    Edge**          left,
    Edge**          right) {
    if (v.first_edge_above_ && v.last_edge_above_) {
        *left  = v.first_edge_above_->left_;
        *right = v.last_edge_above_->right_;
        return;
    }
    Edge* next = nullptr;
    Edge* prev;
    for (prev = edges.tail_; prev != nullptr; prev = prev->left_) {
        if (prev->IsLeftOf(v)) {
            break;
        }
        next = prev;
    }
    *left  = prev;
    *right = next;
}

/**
 * @brief Insert a segment into the incoming fan in angular order.
 * @param v Vertex at the current sweep position.
 * @param c Lexicographic sweep order.
 */
void Triangulator::Edge::InsertAbove(Vertex* v, const Comparator& c) {
    if (top_->point_ == bottom_->point_ || c.SweepLt(bottom_->point_, top_->point_)) {
        return;
    }
    LinkAbove(v);
}

/**
 * @brief Link a strictly ordered edge into the incoming fan.
 * @param v Vertex owning the incoming fan.
 * @pre The endpoints are distinct and sorted in sweep order.
 */
void Triangulator::Edge::LinkAbove(Vertex* v) {
    Edge* prev = nullptr;
    Edge* next;
    for (next = v->first_edge_above_; next; next = next->next_edge_above_) {
        if (next->IsRightOf(*top_)) {
            break;
        }
        prev = next;
    }
    ListInsert<Edge, &Edge::prev_edge_above_, &Edge::next_edge_above_>(
        this, prev, next, &v->first_edge_above_, &v->last_edge_above_);
}

/**
 * @brief Insert a segment into the outgoing fan in angular order.
 * @param v Vertex at the current sweep position.
 * @param c Lexicographic sweep order.
 */
void Triangulator::Edge::InsertBelow(Vertex* v, const Comparator& c) {
    if (top_->point_ == bottom_->point_ || c.SweepLt(bottom_->point_, top_->point_)) {
        return;
    }
    LinkBelow(v);
}

/**
 * @brief Link a strictly ordered edge into the outgoing fan.
 * @param v Vertex owning the outgoing fan.
 * @pre The endpoints are distinct and sorted in sweep order.
 */
void Triangulator::Edge::LinkBelow(Vertex* v) {
    Edge* prev = nullptr;
    Edge* next;
    for (next = v->first_edge_below_; next; next = next->next_edge_below_) {
        if (next->IsRightOf(*bottom_)) {
            break;
        }
        prev = next;
    }
    ListInsert<Edge, &Edge::prev_edge_below_, &Edge::next_edge_below_>(
        this, prev, next, &v->first_edge_below_, &v->last_edge_below_);
}

/**
 * @brief Detach an incoming edge from its endpoint fan.
 * @param edge Segment being processed.
 */
static void RemoveEdgeAbove(Edge* edge) {
    ListRemove<Edge, &Edge::prev_edge_above_, &Edge::next_edge_above_>(
        edge, &edge->bottom_->first_edge_above_, &edge->bottom_->last_edge_above_);
}

/**
 * @brief Detach an outgoing edge from its endpoint fan.
 * @param edge Segment being processed.
 */
static void RemoveEdgeBelow(Edge* edge) {
    ListRemove<Edge, &Edge::prev_edge_below_, &Edge::next_edge_below_>(
        edge, &edge->top_->first_edge_below_, &edge->top_->last_edge_below_);
}

/**
 * @brief Unlink the segment from both endpoint adjacency lists.
 */
void Triangulator::Edge::Disconnect() {
    RemoveEdgeAbove(this);
    RemoveEdgeBelow(this);
}

/**
 * @brief Restore the active list at an earlier sweep vertex.
 * @param activeEdges Active edge chain at the current sweep position.
 * @param current Sweep cursor updated when a repair requires rewinding.
 * @param dst Destination vertex in sweep order.
 * @param c Lexicographic sweep order.
 * @return True on successful repair.
 */
static bool Rewind(EdgeList* activeEdges, Vertex** current, Vertex* dst, const Comparator& c) {
    if (!current || *current == dst || c.SweepLt((*current)->point_, dst->point_)) {
        return true;
    }
    Vertex* v = *current;
    while (v != dst) {
        v = v->prev_;
        for (Edge* e = v->first_edge_below_; e; e = e->next_edge_below_) {
            if (!activeEdges->Remove(e)) {
                return false;
            }
        }
        Edge* leftEdge = v->left_enclosing_edge_;
        for (Edge* e = v->first_edge_above_; e; e = e->next_edge_above_) {
            if (!e) {
                return false;
            }
            if (!activeEdges->Insert(e, leftEdge)) {
                return false;
            }
            leftEdge    = e;
            Vertex* top = e->top_;
            if (!top ||
                (top->left_enclosing_edge_ && !top->left_enclosing_edge_->HasTopAndBottom()) ||
                (top->right_enclosing_edge_ && !top->right_enclosing_edge_->HasTopAndBottom())) {
                return false;
            }
            if (c.SweepLt(top->point_, dst->point_) &&
                ((top->left_enclosing_edge_ && !top->left_enclosing_edge_->IsLeftOf(*top)) ||
                 (top->right_enclosing_edge_ && !top->right_enclosing_edge_->IsRightOf(*top)))) {
                dst = top;
            }
        }
    }
    *current = v;
    return true;
}

/**
 * @brief Move back when an edit invalidates previously processed order.
 * @param edge Segment being processed.
 * @param activeEdges Active edge chain at the current sweep position.
 * @param current Sweep cursor updated when a repair requires rewinding.
 * @param c Lexicographic sweep order.
 * @return True on successful repair.
 */
static bool
RewindIfNecessary(Edge* edge, EdgeList* activeEdges, Vertex** current, const Comparator& c) {
    if (!activeEdges || !current) {
        return true;
    }
    if (!edge) {
        return false;
    }
    Vertex* top    = edge->top_;
    Vertex* bottom = edge->bottom_;
    if (edge->left_) {
        Vertex* leftTop    = edge->left_->top_;
        Vertex* leftBottom = edge->left_->bottom_;
        if (leftTop && leftBottom) {
            if (c.SweepLt(leftTop->point_, top->point_) && !edge->left_->IsLeftOf(*top)) {
                if (!Rewind(activeEdges, current, leftTop, c)) {
                    return false;
                }
            } else if (c.SweepLt(top->point_, leftTop->point_) && !edge->IsRightOf(*leftTop)) {
                if (!Rewind(activeEdges, current, top, c)) {
                    return false;
                }
            } else if (
                c.SweepLt(bottom->point_, leftBottom->point_) && !edge->left_->IsLeftOf(*bottom)) {
                if (!Rewind(activeEdges, current, leftTop, c)) {
                    return false;
                }
            } else if (
                c.SweepLt(leftBottom->point_, bottom->point_) && !edge->IsRightOf(*leftBottom)) {
                if (!Rewind(activeEdges, current, top, c)) {
                    return false;
                }
            }
        }
    }
    if (edge->right_) {
        Vertex* rightTop    = edge->right_->top_;
        Vertex* rightBottom = edge->right_->bottom_;
        if (rightTop && rightBottom) {
            if (c.SweepLt(rightTop->point_, top->point_) && !edge->right_->IsRightOf(*top)) {
                if (!Rewind(activeEdges, current, rightTop, c)) {
                    return false;
                }
            } else if (c.SweepLt(top->point_, rightTop->point_) && !edge->IsLeftOf(*rightTop)) {
                if (!Rewind(activeEdges, current, top, c)) {
                    return false;
                }
            } else if (
                c.SweepLt(bottom->point_, rightBottom->point_) &&
                !edge->right_->IsRightOf(*bottom)) {
                if (!Rewind(activeEdges, current, rightTop, c)) {
                    return false;
                }
            } else if (
                c.SweepLt(rightBottom->point_, bottom->point_) && !edge->IsLeftOf(*rightBottom)) {
                if (!Rewind(activeEdges, current, top, c)) {
                    return false;
                }
            }
        }
    }
    return true;
}

/**
 * @brief Replace the earlier endpoint and repair the active edge order.
 * @param edge Segment being processed.
 * @param v Vertex at the current sweep position.
 * @param activeEdges Active edge chain at the current sweep position.
 * @param current Sweep cursor updated when a repair requires rewinding.
 * @param c Lexicographic sweep order.
 * @return True on successful repair.
 */
bool Triangulator::SetTop(
    Edge*             edge,
    Vertex*           v,
    EdgeList*         activeEdges,
    Vertex**          current,
    const Comparator& c) const {
    RemoveEdgeBelow(edge);
    edge->top_ = v;
    edge->Recompute();
    edge->InsertBelow(v, c);
    if (!RewindIfNecessary(edge, activeEdges, current, c)) {
        return false;
    }
    return this->MergeCollinearEdges(edge, activeEdges, current, c);
}

/**
 * @brief Replace the later endpoint and repair the active edge order.
 * @param edge Segment being processed.
 * @param v Vertex at the current sweep position.
 * @param activeEdges Active edge chain at the current sweep position.
 * @param current Sweep cursor updated when a repair requires rewinding.
 * @param c Lexicographic sweep order.
 * @return True on successful repair.
 */
bool Triangulator::SetBottom(
    Edge*             edge,
    Vertex*           v,
    EdgeList*         activeEdges,
    Vertex**          current,
    const Comparator& c) const {
    RemoveEdgeAbove(edge);
    edge->bottom_ = v;
    edge->Recompute();
    edge->InsertAbove(v, c);
    if (!RewindIfNecessary(edge, activeEdges, current, c)) {
        return false;
    }
    return this->MergeCollinearEdges(edge, activeEdges, current, c);
}

/**
 * @brief Consolidate overlapping incoming segments.
 * @param edge Segment being processed.
 * @param other Second primitive in the comparison.
 * @param activeEdges Active edge chain at the current sweep position.
 * @param current Sweep cursor updated when a repair requires rewinding.
 * @param c Lexicographic sweep order.
 * @return True on successful repair.
 */
bool Triangulator::MergeEdgesAbove(
    Edge*             edge,
    Edge*             other,
    EdgeList*         activeEdges,
    Vertex**          current,
    const Comparator& c) const {
    if (!edge || !other) {
        return false;
    }
    if (Coincident(edge->top_->point_, other->top_->point_)) {
        if (!Rewind(activeEdges, current, edge->top_, c)) {
            return false;
        }
        other->winding_ += edge->winding_;
        edge->Disconnect();
        if (activeEdges) {
            activeEdges->Remove(edge);
        }
        edge->top_ = edge->bottom_ = nullptr;
    } else if (c.SweepLt(edge->top_->point_, other->top_->point_)) {
        if (!Rewind(activeEdges, current, edge->top_, c)) {
            return false;
        }
        other->winding_ += edge->winding_;
        if (!this->SetBottom(edge, other->top_, activeEdges, current, c)) {
            return false;
        }
    } else {
        if (!Rewind(activeEdges, current, other->top_, c)) {
            return false;
        }
        edge->winding_ += other->winding_;
        if (!this->SetBottom(other, edge->top_, activeEdges, current, c)) {
            return false;
        }
    }
    return true;
}

/*
 * NOTE: See MergeEdgesAbove() comment
 */

/**
 * @brief Consolidate overlapping outgoing segments.
 * @param edge Segment being processed.
 * @param other Second primitive in the comparison.
 * @param activeEdges Active edge chain at the current sweep position.
 * @param current Sweep cursor updated when a repair requires rewinding.
 * @param c Lexicographic sweep order.
 * @return True on successful repair.
 */
bool Triangulator::MergeEdgesBelow(
    Edge*             edge,
    Edge*             other,
    EdgeList*         activeEdges,
    Vertex**          current,
    const Comparator& c) const {
    if (!edge || !other) {
        return false;
    }
    if (Coincident(edge->bottom_->point_, other->bottom_->point_)) {
        if (!Rewind(activeEdges, current, edge->top_, c)) {
            return false;
        }
        other->winding_ += edge->winding_;
        edge->Disconnect();
        if (activeEdges) {
            activeEdges->Remove(edge);
        }
        edge->top_ = edge->bottom_ = nullptr;
    } else if (c.SweepLt(edge->bottom_->point_, other->bottom_->point_)) {
        if (!Rewind(activeEdges, current, other->top_, c)) {
            return false;
        }
        edge->winding_ += other->winding_;
        if (!this->SetTop(other, edge->bottom_, activeEdges, current, c)) {
            return false;
        }
    } else {
        if (!Rewind(activeEdges, current, edge->top_, c)) {
            return false;
        }
        other->winding_ += edge->winding_;
        if (!this->SetTop(edge, other->bottom_, activeEdges, current, c)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Test for a shared straight run near the earlier endpoint.
 * @param left Segment on the left side of the interval.
 * @param right Segment on the right side of the interval.
 * @return True when there is a shared straight run near the earlier endpoint.
 */
static bool TopCollinear(Edge* left, Edge* right) {
    if (!left || !right) {
        return false;
    }
    /*
     * Both edges share the opposite endpoint. Equal free endpoints need
     * one explicit test. A collapsed edge has a zero supporting line and
     * therefore also fails the strict pair of orientation tests.
     */
    const auto& a = left->top_->point_;
    const auto& b = right->top_->point_;
    return a == b || !(left->line_.Dist(b) > 0 && right->line_.Dist(a) < 0);
}

/**
 * @brief Test for a shared straight run near the later endpoint.
 * @param left Segment on the left side of the interval.
 * @param right Segment on the right side of the interval.
 * @return True when there is a shared straight run near the later endpoint.
 */
static bool BottomCollinear(Edge* left, Edge* right) {
    if (!left || !right) {
        return false;
    }
    /*
     * Both edges share the opposite endpoint. Equal free endpoints need
     * one explicit test. A collapsed edge has a zero supporting line and
     * therefore also fails the strict pair of orientation tests.
     */
    const auto& a = left->bottom_->point_;
    const auto& b = right->bottom_->point_;
    return a == b || !(left->line_.Dist(b) > 0 && right->line_.Dist(a) < 0);
}

/*
 * How deep of a stack of MergeCollinearEdges() we'll accept
 */

/**
 * @brief Recursion limit for cascading collinear repairs.
 */
static constexpr int kMaxMergeCollinearCalls = 64;

/**
 * @brief Combine incident runs on the same supporting line.
 * @param edge Segment being processed.
 * @param activeEdges Active edge chain at the current sweep position.
 * @param current Sweep cursor updated when a repair requires rewinding.
 * @param c Lexicographic sweep order.
 * @return True on successful repair.
 */
bool Triangulator::MergeCollinearEdges(
    Edge*             edge,
    EdgeList*         activeEdges,
    Vertex**          current,
    const Comparator& c) const {
    /*
     * Stack is unreasonably deep
     */
    if (++merge_collinear_stack_count_ > kMaxMergeCollinearCalls) {
        return false;
    }
    for (;;) {
        if (TopCollinear(edge->prev_edge_above_, edge)) {
            if (!this->MergeEdgesAbove(edge->prev_edge_above_, edge, activeEdges, current, c)) {
                return false;
            }
        } else if (TopCollinear(edge, edge->next_edge_above_)) {
            if (!this->MergeEdgesAbove(edge->next_edge_above_, edge, activeEdges, current, c)) {
                return false;
            }
        } else if (BottomCollinear(edge->prev_edge_below_, edge)) {
            if (!this->MergeEdgesBelow(edge->prev_edge_below_, edge, activeEdges, current, c)) {
                return false;
            }
        } else if (BottomCollinear(edge, edge->next_edge_below_)) {
            if (!this->MergeEdgesBelow(edge->next_edge_below_, edge, activeEdges, current, c)) {
                return false;
            }
        } else {
            break;
        }
    }
    return true;
}

/**
 * @brief Replace a segment by two pieces meeting at a shared vertex.
 * @param edge Segment being processed.
 * @param v Vertex at the current sweep position.
 * @param activeEdges Active edge chain at the current sweep position.
 * @param current Sweep cursor updated when a repair requires rewinding.
 * @param c Lexicographic sweep order.
 * @return Topology change status or failure if repair could not finish.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
Triangulator::EditResult Triangulator::SplitEdge(
    Edge*             edge,
    Vertex*           v,
    EdgeList*         activeEdges,
    Vertex**          current,
    const Comparator& c) {
    if (!edge->top_ || !edge->bottom_ || v == edge->top_ || v == edge->bottom_) {
        return EditResult::UNCHANGED;
    }
    Vertex* top;
    Vertex* bottom;
    int     winding = edge->winding_;
    /*
     * Theoretically, and ideally, the edge betwee p0 and p1 is being split by v, and v is "between"
     * the segment end points according to c. This is equivalent to p0 < v < p1.  Unfortunately, if
     * v was clamped/rounded this relation doesn't always hold.
     */
    if (c.SweepLt(v->point_, edge->top_->point_)) {
        /*
         * Actually "v < p0 < p1": update 'edge' to be v->p1 and add v->p0. We flip the winding on
         * the new edge so that it winds as if it were p0->v.
         */
        top    = v;
        bottom = edge->top_;
        winding *= -1;
        if (!this->SetTop(edge, v, activeEdges, current, c)) {
            return EditResult::ABORTED;
        }
    } else if (c.SweepLt(edge->bottom_->point_, v->point_)) {
        /*
         * Actually "p0 < p1 < v": update 'edge' to be p0->v and add p1->v. We flip the winding on
         * the new edge so that it winds as if it were v->p1.
         */
        top    = edge->bottom_;
        bottom = v;
        winding *= -1;
        if (!this->SetBottom(edge, v, activeEdges, current, c)) {
            return EditResult::ABORTED;
        }
    } else {
        /*
         * The ideal case, "p0 < v < p1": update 'edge' to be p0->v and add v->p1. Original winding
         * is valid for both edges.
         */
        top    = v;
        bottom = edge->bottom_;
        if (!this->SetBottom(edge, v, activeEdges, current, c)) {
            return EditResult::ABORTED;
        }
    }
    Edge* newEdge = this->AllocateEdge(top, bottom, winding, edge->type_);
    /*
     * The split may snap onto a different vertex at the same position.
     * Validate the new segment once before linking either incident fan.
     */
    if (top->point_ != bottom->point_ && !c.SweepLt(bottom->point_, top->point_)) {
        newEdge->LinkBelow(top);
        newEdge->LinkAbove(bottom);
    }
    merge_collinear_stack_count_ = 0;
    if (!this->MergeCollinearEdges(newEdge, activeEdges, current, c)) {
        return EditResult::ABORTED;
    }
    return EditResult::CHANGED;
}

/**
 * @brief Repair the sweep order where adjacent segments intersect.
 * @pre Both segments have live endpoints and distinct starts and ends.
 * @param left Segment on the left side of the interval.
 * @param right Segment on the right side of the interval.
 * @param activeEdges Active edge chain at the current sweep position.
 * @param current Sweep cursor updated when a repair requires rewinding.
 * @param c Lexicographic sweep order.
 * @return Topology change status or failure if repair could not finish.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
Triangulator::EditResult Triangulator::IntersectEdgePair(
    Edge*             left,
    Edge*             right,
    EdgeList*         activeEdges,
    Vertex**          current,
    const Comparator& c) {
    /*
     * Check if the lines intersect as determined by isLeftOf and isRightOf, since that is the
     * source of ground truth. It may suggest an intersection even if Edge::IntersectAdjacent() did
     * not have the precision to check it. In this case we are explicitly correcting the edge
     * topology to match the sided-ness checks.
     */
    Edge*   split   = nullptr;
    Vertex* splitAt = nullptr;
    /*
     * A conflict at the later endpoint takes precedence when both ends
     * disagree. Resolve it first to avoid testing the discarded split.
     */
    if (c.SweepLt(right->bottom_->point_, left->bottom_->point_)) {
        if (!left->IsLeftOf(*right->bottom_)) {
            split   = left;
            splitAt = right->bottom_;
        }
    } else {
        if (!right->IsRightOf(*left->bottom_)) {
            split   = right;
            splitAt = left->bottom_;
        }
    }
    if (!split) {
        if (c.SweepLt(left->top_->point_, right->top_->point_)) {
            if (!left->IsLeftOf(*right->top_)) {
                split   = left;
                splitAt = right->top_;
            }
        } else {
            if (!right->IsRightOf(*left->top_)) {
                split   = right;
                splitAt = left->top_;
            }
        }
    }
    if (!split) {
        return EditResult::UNCHANGED;
    }
    /*
     * Rewind to the top of the edge that is "moving" since this topology correction can change the
     * geometry of the split edge.
     */
    if (!Rewind(activeEdges, current, split->top_, c)) {
        return EditResult::ABORTED;
    }
    return this->SplitEdge(split, splitAt, activeEdges, current, c);
}

/**
 * @brief Orient and attach a bridge with the requested winding scale.
 * @param prev Preceding node in traversal order.
 * @param next Following node in traversal order.
 * @param type Role of the segment in the mesh.
 * @param c Lexicographic sweep order.
 * @param windingScale Multiplier for winding after endpoint orientation.
 * @return Arena-owned bridge or null for a degenerate pair.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
Edge* Triangulator::MakeConnectingEdge(
    Vertex*           prev,
    Vertex*           next,
    EdgeType          type,
    const Comparator& c,
    int               windingScale) {
    if (!prev || !next || prev->point_ == next->point_) {
        return nullptr;
    }
    Edge* edge = this->MakeEdge(prev, next, type, c);
    /*
     * MakeEdge has already ordered two distinct points. At a regular contour
     * vertex neither incident fan has a neighbor to sort or merge against.
     */
    Vertex* top    = edge->top_;
    Vertex* bottom = edge->bottom_;
    edge->winding_ *= windingScale;
    if (!top->first_edge_below_ && !bottom->first_edge_above_) {
        top->first_edge_below_ = top->last_edge_below_ = edge;
        bottom->first_edge_above_ = bottom->last_edge_above_ = edge;
        return edge;
    }
    edge->LinkBelow(top);
    edge->LinkAbove(bottom);
    merge_collinear_stack_count_ = 0;
    this->MergeCollinearEdges(edge, nullptr, nullptr, c);
    return edge;
}

/**
 * @brief Transfer incidence from the discarded vertex to its survivor.
 * @param src Vertex to detach.
 * @param dst Destination vertex in sweep order.
 * @param mesh Vertex chain for the current pass.
 * @param c Lexicographic sweep order.
 */
void Triangulator::MergeVertices(Vertex* src, Vertex* dst, VertexList* mesh, const Comparator& c)
    const {
    dst->alpha_ = std::max(src->alpha_, dst->alpha_);
    if (src->partner_) {
        src->partner_->partner_ = dst;
    }
    /*
     * SetBottom()/SetTop() will call MergeCollinearEdges() but this can recurse,
     * so we need to clear the stack count here.
     */
    while (Edge* edge = src->first_edge_above_) {
        merge_collinear_stack_count_ = 0;
        std::ignore                  = this->SetBottom(edge, dst, nullptr, nullptr, c);
    }
    while (Edge* edge = src->first_edge_below_) {
        merge_collinear_stack_count_ = 0;
        std::ignore                  = this->SetTop(edge, dst, nullptr, nullptr, c);
    }
    mesh->Remove(src);
    dst->synthetic_ = true;
}

/**
 * @brief Insert a generated point near its predecessor in sweep order.
 * @param p Device position in pixels.
 * @param alpha Coverage in the range zero to 255.
 * @param mesh Vertex chain for the current pass.
 * @param reference Nearby vertex from which to search for the insertion point.
 * @param c Lexicographic sweep order.
 * @return Arena-owned insertion in the sorted chain.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
Vertex* Triangulator::MakeSortedVertex(
    const FloatPoint& p,
    std::uint8_t      alpha,
    VertexList*       mesh,
    Vertex*           reference,
    const Comparator& c) const {
    Vertex* prevV = reference;
    while (prevV && c.SweepLt(p, prevV->point_)) {
        prevV = prevV->prev_;
    }
    Vertex* nextV = prevV ? prevV->next_ : mesh->head_;
    while (nextV && c.SweepLt(nextV->point_, p)) {
        prevV = nextV;
        nextV = nextV->next_;
    }
    Vertex* v;
    if (prevV && Coincident(prevV->point_, p)) {
        v = prevV;
    } else if (nextV && Coincident(nextV->point_, p)) {
        v = nextV;
    } else {
        v = alloc_->Make<Vertex>(p, alpha);
        mesh->Insert(v, prevV, nextV);
    }
    return v;
}

/*
 * Clamps x and y coordinates independently, so the returned point will lie within the bounding
 * box formed by the corners of 'min' and 'max' (although min/max here refer to the ordering
 * imposed by 'c').
 */

/**
 * @brief Constrain a computed intersection to an ordered endpoint interval.
 * @param p Device position in pixels.
 * @param min Lower endpoint in sweep order.
 * @param max Upper endpoint in sweep order.
 * @param c Lexicographic sweep order.
 * @return Position bounded by the two endpoints.
 */
static FloatPoint Clamp(FloatPoint p, FloatPoint min, FloatPoint max, const Comparator& c) {
    if (c.direction_ == Comparator::Direction::HORIZONTAL) {
        /*
         * With horizontal sorting, we know min.x <= max.x, but there's no relation between
         * Y components unless min.x == max.x.
         */
        return {
            std::clamp(p.x_, min.x_, max.x_),
            min.y_ < max.y_ ? std::clamp(p.y_, min.y_, max.y_) : std::clamp(p.y_, max.y_, min.y_)};
    } else {
        /*
         * And with vertical sorting, we know Y's relation but not necessarily X's.
         */
        return {
            min.x_ < max.x_ ? std::clamp(p.x_, min.x_, max.x_) : std::clamp(p.x_, max.x_, min.x_),
            std::clamp(p.y_, min.y_, max.y_)};
    }
}

/**
 * @brief Construct a partner along the angle bisector at an intersection.
 * @param edge1 First incident segment.
 * @param edge2 Second incident segment.
 * @param v Vertex at the current sweep position.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
void Triangulator::ComputeBisector(Edge* edge1, Edge* edge2, Vertex* v) const {
    Line line1 = edge1->line_;
    Line line2 = edge2->line_;
    line1.Normalize();
    line2.Normalize();
    double cosAngle = line1.a_ * line2.a_ + line1.b_ * line2.b_;
    if (cosAngle > 0.999) {
        return;
    }
    line1.c_ += edge1->winding_ > 0 ? -1 : 1;
    line2.c_ += edge2->winding_ > 0 ? -1 : 1;
    FloatPoint p;
    if (line1.Intersect(line2, &p)) {
        std::uint8_t alpha = edge1->type_ == EdgeType::OUTER ? 255 : 0;
        v->partner_        = alloc_->Make<Vertex>(p, alpha);
    }
}

/**
 * @brief Test adjacent active edges and insert a shared vertex where necessary.
 * @pre Both active edges must be non-null.
 * @param left Segment on the left side of the interval.
 * @param right Segment on the right side of the interval.
 * @param activeEdges Active edge chain at the current sweep position.
 * @param current Sweep cursor updated when a repair requires rewinding.
 * @param mesh Vertex chain for the current pass.
 * @param c Lexicographic sweep order.
 * @return Topology change status or failure if repair could not finish.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
Triangulator::EditResult Triangulator::CheckForIntersection(
    Edge*             left,
    Edge*             right,
    EdgeList*         activeEdges,
    Vertex**          current,
    VertexList*       mesh,
    const Comparator& c) {
    FloatPoint   p;
    std::uint8_t alpha;
    /*
     * If we are going to call intersect, then there must be tops and bottoms.
     */
    if (!left->top_ || !left->bottom_ || !right->top_ || !right->bottom_) {
        return EditResult::ABORTED;
    }
    /*
     * An already shared start or end is rejected by both intersection tests.
     * Skip both calls while the validated endpoint pointers are still live.
     */
    if (left->top_ == right->top_ || left->bottom_ == right->bottom_) {
        return EditResult::UNCHANGED;
    }
    /*
     * A gap across the sweep rules out a geometric crossing. The independent
     * orientation repair still runs because rounded endpoints may change order.
     * Strict inequalities leave touching and collinear edges on the full path.
     */
    const auto& a        = left->top_->point_;
    const auto& b        = left->bottom_->point_;
    const auto& d        = right->top_->point_;
    const auto& e        = right->bottom_->point_;
    const bool  vertical = c.direction_ == Comparator::Direction::VERTICAL;
    if (vertical ? std::max(a.x_, b.x_) < std::min(d.x_, e.x_)
                 : std::min(a.y_, b.y_) > std::max(d.y_, e.y_)) {
        /*
         * The left edge wins every primary-axis tie because its transverse
         * interval strictly precedes the right one. This also excludes shared
         * endpoints, so both orientation tests can use the line directly.
         */
        const bool leftStarts    = vertical ? a.y_ <= d.y_ : a.x_ <= d.x_;
        const bool rightEnds     = vertical ? e.y_ < b.y_ : e.x_ < b.x_;
        const bool startsOrdered = leftStarts ? left->line_.Dist(d) > 0 : right->line_.Dist(a) < 0;
        const bool endsOrdered   = rightEnds ? left->line_.Dist(e) > 0 : right->line_.Dist(b) < 0;
        if (startsOrdered && endsOrdered) {
            return EditResult::UNCHANGED;
        }
        return this->IntersectEdgePair(left, right, activeEdges, current, c);
    }
    if (left->IntersectAdjacent(*right, p, alpha) && p.IsFinite()) {
        Vertex* v;
        Vertex* top = *current;
        /*
         * If the intersection point is above the current vertex, rewind to the vertex above the
         * intersection.
         */
        while (top && c.SweepLt(p, top->point_)) {
            top = top->prev_;
        }
        /*
         * Always clamp the intersection to lie between the vertices of each segment, since
         * in theory that's where the intersection is, but in reality, floating point error may
         * have computed an intersection beyond a vertex's component(s).
         */
        p = Clamp(p, left->top_->point_, left->bottom_->point_, c);
        p = Clamp(p, right->top_->point_, right->bottom_->point_, c);
        if (Coincident(p, left->top_->point_)) {
            v = left->top_;
        } else if (Coincident(p, left->bottom_->point_)) {
            v = left->bottom_;
        } else if (Coincident(p, right->top_->point_)) {
            v = right->top_;
        } else if (Coincident(p, right->bottom_->point_)) {
            v = right->bottom_;
        } else {
            v = this->MakeSortedVertex(p, alpha, mesh, top, c);
            if (left->top_->partner_) {
                v->synthetic_ = true;
                this->ComputeBisector(left, right, v);
            }
        }
        if (!Rewind(activeEdges, current, top ? top : v, c)) {
            return EditResult::ABORTED;
        }
        if (this->SplitEdge(left, v, activeEdges, current, c) == EditResult::ABORTED) {
            return EditResult::ABORTED;
        }
        if (this->SplitEdge(right, v, activeEdges, current, c) == EditResult::ABORTED) {
            return EditResult::ABORTED;
        }
        v->alpha_ = std::max(v->alpha_, alpha);
        return EditResult::CHANGED;
    }
    return this->IntersectEdgePair(left, right, activeEdges, current, c);
}

/**
 * @brief Remove duplicate and unusable vertices before edge construction.
 * @param contours Array of per-contour vertex chains.
 * @param contourCnt Number of available contour lists.
 */
void Triangulator::SanitizeContours(VertexList* contours, int contourCnt) const {
    for (VertexList* contour = contours; contourCnt > 0; --contourCnt, ++contour) {
        Vertex* prev    = contour->tail_;
        prev->point_.x_ = DoubleToClampedScalar((double)prev->point_.x_);
        prev->point_.y_ = DoubleToClampedScalar((double)prev->point_.y_);
        if (round_vertices_to_quarter_pixel_) {
            Round(&prev->point_);
        }
        for (Vertex* v = contour->head_; v;) {
            v->point_.x_ = DoubleToClampedScalar((double)v->point_.x_);
            v->point_.y_ = DoubleToClampedScalar((double)v->point_.y_);
            if (round_vertices_to_quarter_pixel_) {
                Round(&v->point_);
            }
            Vertex* next     = v->next_;
            Vertex* nextWrap = next ? next : contour->head_;
            if (Coincident(prev->point_, v->point_)) {
                contour->Remove(v);
            } else if (!v->point_.IsFinite()) {
                contour->Remove(v);
            } else if (
                !preserve_collinear_vertices_ &&
                Line(prev->point_, nextWrap->point_).Dist(v->point_) == 0.0) {
                contour->Remove(v);
            } else {
                prev = v;
            }
            v = next;
        }
    }
}

/**
 * @brief Restore predecessor links and coalesce equal positions in the sorted mesh.
 * @tparam RepairOrder Clamp inversions introduced by offset intersection repairs.
 * @param mesh Vertex chain for the current pass.
 * @param c Lexicographic sweep order.
 * @param count Output number of surviving vertices for the sweep budget.
 * @return True if coincident vertices affected mesh complexity.
 */
template <bool RepairOrder>
bool Triangulator::MergeCoincidentVertices(VertexList* mesh, const Comparator& c, int& count)
    const {
    /*
     * Count survivors while their links are hot. Simplification needs this
     * exact count to limit rewinds without an extra dependent pointer walk.
     */
    count = mesh->head_ ? 1 : 0;
    if (!mesh->head_) {
        return false;
    }
    /*
     * Sorting and merging consume only forward links. Rebuild predecessors while
     * coalescing equal points so the sweep never needs a separate repair walk.
     */
    bool    merged   = false;
    Vertex* previous = mesh->head_;
    previous->prev_  = nullptr;
    for (Vertex* v = previous->next_; v;) {
        v->prev_     = previous;
        Vertex* next = v->next_;
        if (RepairOrder && c.SweepLt(v->point_, previous->point_)) {
            v->point_ = v->prev_->point_;
        }
        if (Coincident(v->prev_->point_, v->point_)) {
            this->MergeVertices(v, v->prev_, mesh, c);
            merged = true;
        } else {
            previous = v;
            ++count;
        }
        v = next;
    }
    mesh->tail_ = previous;
    return merged;
}

/*
 * Stage 2: convert the contours to a mesh of edges connecting the vertices.
 */

/**
 * @brief Connect contour neighbors and orient each segment in sweep order.
 * @param contours Array of per-contour vertex chains.
 * @param contourCnt Number of available contour lists.
 * @param mesh Vertex chain for the current pass.
 * @param c Lexicographic sweep order.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
void Triangulator::BuildEdges(
    VertexList*       contours,
    int               contourCnt,
    VertexList*       mesh,
    const Comparator& c) {
    for (VertexList* contour = contours; contourCnt > 0; --contourCnt, ++contour) {
        Vertex* prev = contour->tail_;
        for (Vertex* v = contour->head_; v;) {
            Vertex* next = v->next_;
            this->MakeConnectingEdge(prev, v, EdgeType::INNER, c);
            prev = v;
            v    = next;
        }
        /*
         * Connecting edges leaves the contour links intact. Splice the complete
         * chain only after closing its last edge against its original head.
         */
        mesh->Append(*contour);
    }
}

/**
 * @brief Combine forward chains, taking the later input first on coincident vertices.
 * @param front Earlier run in contour order.
 * @param back Later run in contour order.
 * @return Head of the merged run with backward links deferred.
 */
template <CompareFunc SweepLt>
static Vertex* MergeRuns(Vertex* front, Vertex* back) noexcept {
    Vertex*  result = nullptr;
    Vertex** link   = &result;
    while (front && back) {
        Vertex*& selected = SweepLt(front->point_, back->point_) ? front : back;
        *link             = selected;
        link              = &selected->next_;
        selected          = *link;
    }
    *link = front ? front : back;
    return result;
}

/**
 * @brief Merge natural runs without repeatedly scanning for midpoints or writing back links.
 * @param vertices Contour list receiving the sorted head. The caller must restore backward links.
 */
template <CompareFunc SweepLt>
static void MergeSort(VertexList* vertices) noexcept {
    /*
     * A set bit in the run count owns one pending chain. Merging on carries
     * bounds the stack by the number of bits in an addressable vertex count.
     */
    Vertex*     pending[std::numeric_limits<std::size_t>::digits];
    std::size_t count  = 0;
    Vertex*     cursor = vertices->head_;
    while (cursor) {
        Vertex* run  = cursor;
        Vertex* next = cursor->next_;
        if (next && !SweepLt(cursor->point_, next->point_)) {
            /*
             * The reference merge takes the right half on ties. Reverse equal
             * points inside descending runs and exclude them from ascending runs.
             */
            cursor->next_ = nullptr;
            do {
                cursor        = next;
                next          = cursor->next_;
                cursor->next_ = run;
                run           = cursor;
            } while (next && !SweepLt(cursor->point_, next->point_));
        } else {
            while (next && SweepLt(cursor->point_, next->point_)) {
                cursor = next;
                next   = cursor->next_;
            }
            cursor->next_ = nullptr;
        }
        cursor            = next;
        std::size_t level = 0;
        for (auto bits = count; bits & 1; bits >>= 1) {
            run = MergeRuns<SweepLt>(pending[level++], run);
        }
        pending[level] = run;
        ++count;
    }
    Vertex* sorted = nullptr;
    for (std::size_t level = 0; count; count >>= 1, ++level) {
        if (count & 1) {
            sorted = MergeRuns<SweepLt>(pending[level], sorted);
        }
    }
    vertices->head_ = sorted;
}

/**
 * @brief Split crossings and coalesce overlaps while advancing the sweep.
 * @param mesh Vertex chain for the current pass.
 * @param c Lexicographic sweep order.
 * @param initialNumVertices Number of vertices surviving the preceding merge pass.
 * @return Whether the mesh was simple, repaired or aborted.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
Triangulator::SimplifyResult
Triangulator::Simplify(VertexList* mesh, const Comparator& c, int initialNumVertices) {
    int initialNumEdges = num_edges_;

    int      numSelfIntersections = 0;
    EdgeList activeEdges;
    auto     result             = SimplifyResult::ALREADY_SIMPLE;
    int      numVisitedVertices = 0;
    for (Vertex* v = mesh->head_; v != nullptr; v = v->next_) {
        ++numVisitedVertices;
        if (!v->IsConnected()) {
            continue;
        }
        /*
         * The max increase across all skps, svgs and gms with only the triangulating and SW path
         * renderers enabled and with the triangulator's maxVerbCount set to the Chrome value is
         * 17x.
         */
        if (num_edges_ > 170LL * initialNumEdges) {
            return SimplifyResult::FAILED;
        }
        if (numVisitedVertices > 170LL * initialNumVertices) {
            return SimplifyResult::FAILED;
        }
        Edge* leftEnclosingEdge;
        Edge* rightEnclosingEdge;
        bool  restartChecks;
        do {
            restartChecks = false;
            FindEnclosingEdges(*v, activeEdges, &leftEnclosingEdge, &rightEnclosingEdge);
            v->left_enclosing_edge_  = leftEnclosingEdge;
            v->right_enclosing_edge_ = rightEnclosingEdge;
            /*
             * A fan with no enclosing neighbor cannot meet an active segment.
             * After a local maximum only the newly adjacent pair needs a test.
             * The cursor can move during an edit, so restart before visiting
             * another outgoing edge or reading a stale enclosing pointer.
             */
            if (!leftEnclosingEdge && !rightEnclosingEdge) {
                break;
            }
            EditResult edit = EditResult::UNCHANGED;
            if (v->first_edge_below_) {
                for (Edge* edge = v->first_edge_below_; edge; edge = edge->next_edge_below_) {
                    if (leftEnclosingEdge) {
                        edit = CheckForIntersection(
                            leftEnclosingEdge, edge, &activeEdges, &v, mesh, c);
                        if (edit != EditResult::UNCHANGED) {
                            break;
                        }
                    }
                    if (rightEnclosingEdge) {
                        edit = CheckForIntersection(
                            edge, rightEnclosingEdge, &activeEdges, &v, mesh, c);
                        if (edit != EditResult::UNCHANGED) {
                            break;
                        }
                    }
                }
            } else if (leftEnclosingEdge && rightEnclosingEdge) {
                edit = CheckForIntersection(
                    leftEnclosingEdge, rightEnclosingEdge, &activeEdges, &v, mesh, c);
            }
            if (edit == EditResult::ABORTED) {
                return SimplifyResult::FAILED;
            }
            if (edit == EditResult::CHANGED) {
                /*
                 * Only a topology change can exhaust the intersection budget.
                 */
                if (++numSelfIntersections > 500000) {
                    return SimplifyResult::FAILED;
                }
                result        = SimplifyResult::FOUND_SELF_INTERSECTION;
                restartChecks = true;
            }
        } while (restartChecks);
        for (Edge* e = v->first_edge_above_; e; e = e->next_edge_above_) {
            if (!activeEdges.Remove(e)) {
                return SimplifyResult::FAILED;
            }
        }
        Edge* leftEdge = leftEnclosingEdge;
        for (Edge* e = v->first_edge_below_; e; e = e->next_edge_below_) {
            activeEdges.Insert(e, leftEdge);
            leftEdge = e;
        }
    }
    return result;
}

/*
 * Stage 5: Tessellate the simplified mesh into monotone polygons.
 */

/**
 * @brief Build monotone chains from the ordered planar mesh.
 * @param vertices Vertex chain in sweep order.
 * @param order Sweep ordering inherited by the coverage pass.
 * @return Arena-owned region list and a success flag distinguishing empty output from failure.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
std::tuple<Poly*, bool> Triangulator::Tessellate(
    const VertexList&                  vertices,
    [[maybe_unused]] const Comparator& order) {
    EdgeList activeEdges;
    Poly*    polys = nullptr;
    for (Vertex* v = vertices.head_; v != nullptr; v = v->next_) {
        if (!v->IsConnected()) {
            continue;
        }
        Edge* leftEnclosingEdge;
        Edge* rightEnclosingEdge;
        FindEnclosingEdges(*v, activeEdges, &leftEnclosingEdge, &rightEnclosingEdge);
        Poly* leftPoly;
        Poly* rightPoly;
        if (v->first_edge_above_) {
            leftPoly  = v->first_edge_above_->left_poly_;
            rightPoly = v->last_edge_above_->right_poly_;
        } else {
            leftPoly  = leftEnclosingEdge ? leftEnclosingEdge->right_poly_ : nullptr;
            rightPoly = rightEnclosingEdge ? rightEnclosingEdge->left_poly_ : nullptr;
        }
        if (v->first_edge_above_) {
            if (leftPoly) {
                leftPoly = leftPoly->AddEdge(v->first_edge_above_, Side::RIGHT, this);
            }
            if (rightPoly) {
                rightPoly = rightPoly->AddEdge(v->last_edge_above_, Side::LEFT, this);
            }
            for (Edge* e = v->first_edge_above_; e != v->last_edge_above_;
                 e       = e->next_edge_above_) {
                Edge* rightEdge = e->next_edge_above_;
                activeEdges.Remove(e);
                if (e->right_poly_) {
                    e->right_poly_->AddEdge(e, Side::LEFT, this);
                }
                if (rightEdge->left_poly_ && rightEdge->left_poly_ != e->right_poly_) {
                    rightEdge->left_poly_->AddEdge(e, Side::RIGHT, this);
                }
            }
            activeEdges.Remove(v->last_edge_above_);
            if (!v->first_edge_below_) {
                if (leftPoly && rightPoly && leftPoly != rightPoly) {
                    rightPoly->partner_ = leftPoly;
                    leftPoly->partner_  = rightPoly;
                }
            }
        }
        if (v->first_edge_below_) {
            if (!v->first_edge_above_) {
                if (leftPoly && rightPoly) {
                    if (leftPoly == rightPoly) {
                        if (leftPoly->tail_ && leftPoly->tail_->side_ == Side::LEFT) {
                            leftPoly =
                                this->MakePoly(&polys, leftPoly->LastVertex(), leftPoly->winding_);
                            leftEnclosingEdge->right_poly_ = leftPoly;
                        } else {
                            rightPoly = this->MakePoly(
                                &polys, rightPoly->LastVertex(), rightPoly->winding_);
                            rightEnclosingEdge->left_poly_ = rightPoly;
                        }
                    }
                    ChainEdge* join =
                        alloc_->Make<ChainEdge>(leftPoly->LastVertex(), v, 1, EdgeType::INNER);
                    leftPoly  = leftPoly->AddEdge(join, Side::RIGHT, this);
                    rightPoly = rightPoly->AddEdge(join, Side::LEFT, this);
                }
            }
            Edge* leftEdge       = v->first_edge_below_;
            leftEdge->left_poly_ = leftPoly;
            activeEdges.Insert(leftEdge, leftEnclosingEdge);
            for (Edge* rightEdge = leftEdge->next_edge_below_; rightEdge;
                 rightEdge       = rightEdge->next_edge_below_) {
                activeEdges.Insert(rightEdge, leftEdge);
                int winding = leftEdge->left_poly_ ? leftEdge->left_poly_->winding_ : 0;
                winding += leftEdge->winding_;
                if (winding != 0) {
                    Poly* poly            = this->MakePoly(&polys, v, winding);
                    leftEdge->right_poly_ = rightEdge->left_poly_ = poly;
                }
                leftEdge = rightEdge;
            }
            v->last_edge_below_->right_poly_ = rightPoly;
        }
    }
    return {polys, true};
}

/*
 * This is a driver function that calls stages 2-5 in turn.
 */

/**
 * @brief Clean and connect flattened contours before sweep sorting.
 * @param contours Array of per-contour vertex chains.
 * @param contourCnt Number of available contour lists.
 * @param mesh Vertex chain for the current pass.
 * @param c Lexicographic sweep order.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
void Triangulator::ContoursToMesh(
    VertexList*       contours,
    int               contourCnt,
    VertexList*       mesh,
    const Comparator& c) {
    this->SanitizeContours(contours, contourCnt);
    this->BuildEdges(contours, contourCnt, mesh, c);
}

/**
 * @brief Merge two offset chains and restore links while coalescing shared positions.
 * @param front First chain consumed by the merge.
 * @param back Second chain, selected first on equal positions.
 * @param result Destination for the doubly linked sweep chain.
 * @param c Lexicographic sweep order.
 * @return Number of vertices remaining in the combined chain.
 */
int Triangulator::MergeOffsets(
    VertexList&       front,
    VertexList&       back,
    VertexList&       result,
    const Comparator& c) const {
    result.head_ = c.direction_ == Comparator::Direction::HORIZONTAL
                       ? MergeRuns<SweepLtHoriz>(front.head_, back.head_)
                       : MergeRuns<SweepLtVert>(front.head_, back.head_);
    front        = {};
    back         = {};
    int count;
    MergeCoincidentVertices<true>(&result, c, count);
    return count;
}

/**
 * @brief Sort and coalesce vertices along the longer axis of the path bounds.
 * @param vertices Contour list replaced by the doubly linked sweep chain.
 * @param c Lexicographic sweep order.
 * @param count Output number of surviving vertices for the sweep budget.
 * @return True when coincident vertices were merged.
 */
bool Triangulator::SortMesh(VertexList* vertices, const Comparator& c, int& count) const {
    if (c.direction_ == Comparator::Direction::HORIZONTAL) {
        MergeSort<SweepLtHoriz>(vertices);
    } else {
        MergeSort<SweepLtVert>(vertices);
    }
    return MergeCoincidentVertices<false>(vertices, c, count);
}

/**
 * @brief Partition flattened contours into monotone winding regions.
 * @param contours Array of per-contour vertex chains.
 * @param contourCnt Number of available contour lists.
 * @return Arena-owned region list and a success flag distinguishing empty output from failure.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
std::tuple<Poly*, bool> Triangulator::ContoursToPolys(VertexList* contours, int contourCnt) {
    const FloatRect& pathBounds = path_.GetBounds();
    Comparator       c(
        pathBounds.Width() > pathBounds.Height() ? Comparator::Direction::HORIZONTAL
                                                 : Comparator::Direction::VERTICAL);
    VertexList mesh;
    this->ContoursToMesh(contours, contourCnt, &mesh, c);
    int vertices;
    SortMesh(&mesh, c, vertices);
    auto result = this->Simplify(&mesh, c, vertices);
    if (result == SimplifyResult::FAILED) {
        return {nullptr, false};
    }
    return this->Tessellate(mesh, c);
}

/*
 * Stage 6: Triangulate the monotone polygons into a vertex buffer.
 */

/**
 * @brief Visit selected winding regions in painter order.
 * @param polys Head of the winding regions or null for empty geometry.
 * @param overrideFillType Interior rule for this emission pass.
 * @param data Borrowed triangle destination and viewport mapping.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
void Triangulator::PolysToTriangles(
    Poly*                 polys,
    ContourPathFillType   overrideFillType,
    const TriangleStream& data) const {
    for (Poly* poly = polys; poly; poly = poly->next_) {
        if (SelectInterior(overrideFillType, poly)) {
            this->EmitPoly(poly, data);
        }
    }
    return;
}

/**
 * @brief Count input contours requiring independent vertex lists.
 * @param path Input contours borrowed until triangulation completes.
 * @return Number of input contours.
 */
static int GetContourCount(const ContourPath& path) {
    /*
     * Normalization inserts a move before every contour. The reader suppresses a
     * trailing move, and synthetic closing edges never start a new contour.
     */
    if (path.verbs_.empty()) {
        return 0;
    }
    const auto end = path.verbs_.end() - (path.verbs_.back() == ContourPathVerb::MOVE);
    return static_cast<int>(std::count(path.verbs_.begin(), end, ContourPathVerb::MOVE));
}

/**
 * @brief Flatten and partition the input according to the chosen sweep.
 * @param tolerance Maximum chord error in device pixels.
 * @param clipBounds Device bounds for inverse fills.
 * @param isLinear Output flag cleared when a curve requires subdivision.
 * @return Arena-owned region list and a success flag distinguishing empty output from failure.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
std::tuple<Poly*, bool>
Triangulator::PathToPolys(float tolerance, const FloatRect& clipBounds, bool* isLinear) {
    int contourCnt = GetContourCount(path_);
    if (contourCnt <= 0) {
        *isLinear = true;
        return {nullptr, true};
    }
    if (ContourPathFillTypeIsInverse(path_.GetFillType())) {
        contourCnt++;
    }
    auto* contours = alloc_->MakeArrayDefault<VertexList>(contourCnt);
    this->PathToContours(tolerance, clipBounds, contours, isLinear);
    return this->ContoursToPolys(contours, contourCnt);
}

/**
 * @brief Bound output vertices for regions selected by the fill rule.
 * @param polys Head of the winding regions or null for empty geometry.
 * @param overrideFillType Interior rule for this emission pass.
 * @return Upper bound in vertices before degenerate triangle rejection.
 */
std::int64_t Triangulator::CountPoints(Poly* polys, ContourPathFillType overrideFillType) {
    std::int64_t count = 0;
    for (Poly* poly = polys; poly; poly = poly->next_) {
        if (SelectInterior(overrideFillType, poly) && poly->count_ >= 3) {
            count += (poly->count_ - 2) * 3LL;
        }
    }
    return count;
}

/*
 * Stage 6: Triangulate the monotone polygons into a vertex buffer.
 */

/**
 * @brief Visit selected winding regions in painter order.
 * @param polys Head of the winding regions or null for empty geometry.
 * @param stream Borrowed destination for ordered triangles.
 * @return Vertex count, zero for empty output or a negative value on overflow.
 * @throws std::bad_alloc If scratch or output storage cannot grow.
 */
int Triangulator::PolysToTriangles(Poly* polys, const TriangleStream& stream) const {
    std::int64_t count64 = CountPoints(polys, path_.GetFillType());
    if (count64 == 0) {
        return 0;
    }
    if (count64 < 0 || count64 > 3 * 1024 * 1024) {
        return -1;
    }
    const auto start = stream.output_.size();
    stream.Reserve(count64 / 3);
    this->PolysToTriangles(polys, path_.GetFillType(), stream);
    return static_cast<int>(stream.output_.size() - start) * 3;
}

}
