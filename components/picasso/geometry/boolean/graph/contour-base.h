/**
 * @file contour-base.h
 * @brief Segment chain and bounds for one operand contour.
 */

/*
 * Copyright 2013 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_CONTOUR_BASE_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_CONTOUR_BASE_H

#include "../curve/arithmetic.h"
#include "../curve/bounds.h"
#include "segment.h"
#include "span.h"

namespace XOS::Picasso::Detail::Boolean {

class GraphAngle;
class GraphCoincidence;
class ContourPathWriter;
enum class GraphRayDir;
struct GraphRayHit;

/**
 * @brief Links the source edges of one contour and caches their combined bounds.
 */
class GraphContour {
public:

    /**
     * @brief Initialize the contour with an empty segment chain.
     */
    GraphContour() {
        Reset();
    }

    /**
     * @brief Compare the keys used to order the sweep.
     * @param rh Other value in this component-wise operation.
     * @return True when this key sorts first.
     */
    bool operator<(const GraphContour& rh) const {
        return bounds_.top_ == rh.bounds_.top_ ? bounds_.left_ < rh.bounds_.left_
                                               : bounds_.top_ < rh.bounds_.top_;
    }

    /**
     * @brief Register the conic.
     * @param pts Control points in path order.
     * @param weight Middle control weight, ignored for polynomial segments.
     */
    void AddConic(FloatPoint pts[3], Scalar weight) {
        AppendSegment().AddConic(pts, weight, this);
    }

    /**
     * @brief Register the cubic.
     * @param pts Control points in path order.
     */
    void AddCubic(FloatPoint pts[4]) {
        AppendSegment().AddCubic(pts, this);
    }

    /**
     * @brief Register the line.
     * @param pts Control points in path order.
     * @return Borrowed graph segment within the current operation.
     */
    GraphSegment* AddLine(FloatPoint pts[2]) {
        return AppendSegment().AddLine(pts, this);
    }

    /**
     * @brief Register the quadratic.
     * @param pts Control points in path order.
     */
    void AddQuad(FloatPoint pts[3]) {
        AppendSegment().AddQuad(pts, this);
    }

    /**
     * @brief Attach a new edge to the tail using inline storage for the first edge.
     * @return Borrowed graph segment within the current operation.
     */
    GraphSegment& AppendSegment() {
        GraphSegment* result =
            count_++ ? this->GlobalState()->Allocator()->Make<GraphSegment>() : &head_;
        result->SetPrev(tail_);
        if (tail_) {
            tail_->SetNext(result);
        }
        tail_ = result;
        return *result;
    }

    /**
     * @brief Read the axis-aligned enclosure in path units.
     * @return Borrowed axis-aligned enclosure in path units within this operation.
     */
    const GraphBounds& Bounds() const {
        return bounds_;
    }

    /**
     * @brief Construct both directed incidences for each surviving span.
     */
    void CalcAngles() {
        GraphSegment* segment = &head_;
        do {
            segment->CalcAngles();
        } while ((segment = segment->Next()));
    }

    /**
     * @brief Finalize the enclosure after appending the last edge.
     */
    void Complete() {
        SetBounds();
    }

    /**
     * @brief Read the number of active elements.
     * @return Number of active elements.
     */
    int Count() const {
        return count_;
    }

    /**
     * @brief Read the shared state of this operation.
     * @return Borrowed shared state of this operation within this operation.
     */
    GraphGlobalState* GlobalState() const {
        return state_;
    }

    /**
     * @brief Read the completion flag for boundary traversal.
     * @return True when no further traversal is required.
     */
    bool Done() const {
        return done_;
    }

    /**
     * @brief Read the terminal split location.
     * @return Borrowed terminal split location within this operation.
     */
    const FloatPoint& End() const {
        return tail_->Pts()[GraphVerbToPoints(tail_->Verb())];
    }

    /**
     * @brief Locate a topmost unfinished span with unambiguous traversal order.
     * @param contourHead First contour in the current arrangement.
     * @return Borrowed graph span within the current operation.
     */
    GraphSpan* FindSortableTop(GraphContour* contourHead);

    /**
     * @brief Read the first element in traversal order.
     * @return Borrowed first element in traversal order within this operation.
     */
    GraphSegment* First() {
        return &head_;
    }

    /**
     * @brief Read the first element in traversal order.
     * @return Borrowed first element in traversal order within this operation.
     */
    const GraphSegment* First() const {
        return &head_;
    }

    /**
     * @brief Initialize the state required before the first traversal.
     * @param globalState Graph state shared for this operation.
     * @param operand Whether the edge belongs to the second operand.
     * @param isXor Whether to count crossings modulo two.
     */
    void Init(GraphGlobalState* globalState, bool operand, bool isXor) {
        state_   = globalState;
        operand_ = operand;
        xor_     = isXor;
    }

    /**
     * @brief Check whether the current traversal runs counterclockwise.
     * @return Orientation determined from the cross product.
     */
    int IsCcw() const {
        return ccw_;
    }

    /**
     * @brief Check whether crossing parity determines membership.
     * @return True when the fill convention counts crossings modulo two.
     */
    bool IsXor() const {
        return xor_;
    }

    /**
     * @brief Link adjacent source edges at their common endpoint.
     */
    void JoinSegments() {
        GraphSegment* segment = &head_;
        GraphSegment* next;
        do {
            next = segment->Next();
            segment->JoinEnds(next ? next : &head_);
        } while ((segment = next));
    }

    /**
     * @brief Mark every remaining interval as consumed.
     */
    void MarkAllDone() {
        GraphSegment* segment = &head_;
        do {
            segment->MarkAllDone();
        } while ((segment = segment->Next()));
    }

    /*
     * Please keep this aligned with debugMissingCoincidence()
     */

    /**
     * @brief Detect shared intervals implied by adjacent contacts.
     * @return True when additional shared intervals were inferred.
     */
    bool MissingCoincidence() {
        GraphSegment* segment = &head_;
        bool          result  = false;
        do {
            if (segment->MissingCoincidence()) {
                result = true;
            }
            segment = segment->Next();
        } while (segment);
        return result;
    }

    /**
     * @brief Combine multiple parameter records at one geometric location.
     * @return True when multiple contacts could be aligned.
     */
    bool MoveMultiples() {
        GraphSegment* segment = &head_;
        do {
            if (!segment->MoveMultiples()) {
                return false;
            }
        } while ((segment = segment->Next()));
        return true;
    }

    /**
     * @brief Reconcile neighboring split locations within numerical precision.
     * @return True when adjacent contacts could be reconciled.
     */
    bool MoveNearby() {
        GraphSegment* segment = &head_;
        do {
            if (!segment->MoveNearby()) {
                return false;
            }
        } while ((segment = segment->Next()));
        return true;
    }

    /**
     * @brief Read the next link in traversal order.
     * @return Borrowed next link in traversal order within this operation.
     */
    GraphContour* Next() {
        return next_;
    }

    /**
     * @brief Read the next link in traversal order.
     * @return Borrowed next link in traversal order within this operation.
     */
    const GraphContour* Next() const {
        return next_;
    }

    /**
     * @brief Read the second-operand flag.
     * @return True when the edge belongs to the second input.
     */
    bool Operand() const {
        return operand_;
    }

    /**
     * @brief Read the parity flag of the other operand.
     * @return True when the other operand uses parity.
     */
    bool OppXor() const {
        return opp_xor_;
    }

    /**
     * @brief Accumulate eligible crossings of the winding probe.
     * @param base Reference crossing used to classify subsequent hits.
     * @param dir Direction used to probe the arrangement.
     * @param hits Linked list of crossings on the current ray.
     * @param allocator Storage retained until the operation ends.
     */
    void RayCheck(const GraphRayHit& base, GraphRayDir dir, GraphRayHit** hits, Arena* allocator);

    /**
     * @brief Restore the initial state for another input.
     */
    void Reset() {
        tail_  = nullptr;
        next_  = nullptr;
        count_ = 0;
        done_  = false;
    }

    /**
     * @brief Reset the reverse flag.
     */
    void ResetReverse() {
        GraphContour* next = this;
        do {
            if (!next->Count()) {
                continue;
            }
            next->ccw_     = -1;
            next->reverse_ = false;
        } while ((next = next->Next()));
    }

    /**
     * @brief Check whether parameter order is reversed.
     * @return True when the traversal opposes increasing parameter order.
     */
    bool Reversed() const {
        return reverse_;
    }

    /**
     * @brief Compute an enclosure from the supplied geometry.
     */
    void SetBounds() {
        const GraphSegment* segment = &head_;
        bounds_                     = segment->Bounds();
        while ((segment = segment->Next())) {
            bounds_.Add(segment->Bounds());
        }
    }

    /**
     * @brief Record the counterclockwise flag.
     * @param ccw Whether traversal runs counterclockwise.
     */
    void SetCcw(int ccw) {
        ccw_ = ccw;
    }

    /**
     * @brief Record the shared state of this operation.
     * @param state Operation state shared across the contour chain.
     */
    void SetGlobalState(GraphGlobalState* state) {
        state_ = state;
    }

    /**
     * @brief Record the next link in traversal order.
     * @param contour Contour owning the source edge.
     */
    void SetNext(GraphContour* contour) {
        next_ = contour;
    }

    /**
     * @brief Record the second-operand flag.
     * @param isOp Whether the traversal combines two operands.
     */
    void SetOperand(bool isOp) {
        operand_ = isOp;
    }

    /**
     * @brief Record the parity flag of the other operand.
     * @param isOppXor Whether the opposite input uses crossing parity.
     */
    void SetOppXor(bool isOppXor) {
        opp_xor_ = isOppXor;
    }

    /**
     * @brief Record the reverse flag.
     */
    void SetReverse() {
        reverse_ = true;
    }

    /**
     * @brief Record the crossing parity flag.
     * @param isXor Whether to count crossings modulo two.
     */
    void SetXor(bool isXor) {
        xor_ = isXor;
    }

    /**
     * @brief Establish the cyclic order of the incident half-edges.
     * @return True when each incident edge was placed in cyclic order.
     */
    bool SortAngles() {
        GraphSegment* segment = &head_;
        do {
            if (!segment->SortAngles()) {
                return false;
            }
        } while ((segment = segment->Next()));
        return true;
    }

    /**
     * @brief Read the initial split location.
     * @return Borrowed initial split location within this operation.
     */
    const FloatPoint& Start() const {
        return head_.Pts()[0];
    }

    /**
     * @brief Append a restricted edge in decreasing parameter order.
     * @param path Source contour stream.
     */
    void ToPartialBackward(ContourPathWriter* path) const {
        const GraphSegment* segment = tail_;
        do {
            (segment->AddCurveTo(segment->Tail(), segment->Head(), path));
        } while ((segment = segment->Prev()));
    }

    /**
     * @brief Append a restricted edge in increasing parameter order.
     * @param path Source contour stream.
     */
    void ToPartialForward(ContourPathWriter* path) const {
        const GraphSegment* segment = &head_;
        do {
            (segment->AddCurveTo(segment->Head(), segment->Tail(), path));
        } while ((segment = segment->Next()));
    }

    /**
     * @brief Emit the contour in reverse order.
     * @param path Source contour stream.
     */
    void ToReversePath(ContourPathWriter* path) const;

    /**
     * @brief Emit the contour in source order.
     * @param path Source contour stream.
     */
    void ToPath(ContourPathWriter* path) const;

    /**
     * @brief Find an interval that has not yet been consumed.
     * @return Borrowed graph span within the current operation.
     */
    GraphSpan* UndoneSpan();

protected:

    /**
     * @brief Operation-local graph state shared by the contour chain.
     */
    GraphGlobalState* state_;

    /**
     * @brief First node in traversal order.
     */
    GraphSegment head_;

    /**
     * @brief Last node in traversal order.
     */
    GraphSegment* tail_;

    /**
     * @brief Successor in traversal order.
     */
    GraphContour* next_;

    /**
     * @brief Conservative spatial extent in path coordinates.
     */
    GraphBounds bounds_;

    /**
     * @brief Whether the angular traversal proceeds counterclockwise.
     */
    int ccw_;

    /**
     * @brief Number of live elements in this chain.
     */
    int count_;

    /**
     * @brief First segment in the current sorted traversal.
     */
    int first_sorted_;

    /*
     * set by find top segment
     */

    /**
     * @brief Whether this portion of the arrangement has been consumed.
     */
    bool done_;

    /*
     * true for the second argument to a binary operator
     */

    /**
     * @brief Whether this edge belongs to the second input.
     */
    bool operand_;

    /*
     * true if contour should be reverse written to path (used only by fix winding)
     */

    /**
     * @brief Whether the interval is traversed against increasing parameter.
     */
    bool reverse_;

    /*
     * set if original path had even-odd fill
     */

    /**
     * @brief Whether the operand uses the low bit of the winding count.
     */
    bool xor_;

    /*
     * set if opposite path had even-odd fill
     */

    /**
     * @brief Whether the opposite operand uses crossing parity.
     */
    bool opp_xor_;
};

}

#endif
