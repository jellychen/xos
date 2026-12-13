/**
 * @file segment.h
 * @brief Split locations, directed intervals and winding along one source edge.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_SEGMENT_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_SEGMENT_H

#include "../curve/arithmetic.h"
#include "../curve/bounds.h"
#include "../curve/conic.h"
#include "../curve/cubic.h"
#include "../curve/curve.h"
#include "../curve/point.h"
#include "../curve/quad.h"
#include "../storage.h"
#include "angle.h"
#include "span.h"

namespace XOS::Picasso::Detail::Boolean {

enum class GraphRayDir;
class GraphCoincidence;
class GraphContour;
class ContourPathWriter;
struct GraphRayHit;
template <typename T>
class Buffer;

/**
 * @brief Owns an ordered chain of split locations on one source edge.
 */
class GraphSegment {
public:

    /**
     * @brief Compare the keys used to order the sweep.
     * @param rh Other value in this component-wise operation.
     * @return True when this key sorts first.
     */
    bool operator<(const GraphSegment& rh) const {
        return bounds_.top_ < rh.bounds_.top_;
    }

    /**
     * @brief Locate an outgoing edge that separates selected and unselected faces.
     * @param start Start of the directed interval.
     * @param startPtr Start location updated as traversal advances.
     * @param endPtr End location updated as traversal advances.
     * @param done Indicates that traversal of this branch has completed.
     * @return Borrowed graph angle within the current operation.
     */
    GraphAngle*
    ActiveAngle(GraphSpanBase* start, GraphSpanBase** startPtr, GraphSpanBase** endPtr, bool* done);

    /**
     * @brief Inspect the inner face while chasing an active direction.
     * @param start Start of the directed interval.
     * @param startPtr Start location updated as traversal advances.
     * @param endPtr End location updated as traversal advances.
     * @param done Indicates that traversal of this branch has completed.
     * @return Borrowed graph angle within the current operation.
     */
    GraphAngle* ActiveAngleInner(
        GraphSpanBase*  start,
        GraphSpanBase** startPtr,
        GraphSpanBase** endPtr,
        bool*           done);

    /**
     * @brief Search the other incidences at the current vertex.
     * @param start Start of the directed interval.
     * @param startPtr Start location updated as traversal advances.
     * @param endPtr End location updated as traversal advances.
     * @param done Indicates that traversal of this branch has completed.
     * @return Borrowed graph angle within the current operation.
     */
    GraphAngle* ActiveAngleOther(
        GraphSpanBase*  start,
        GraphSpanBase** startPtr,
        GraphSpanBase** endPtr,
        bool*           done);

    /**
     * @brief Determine whether crossing the span changes the binary fill result.
     * @param start Start of the directed interval.
     * @param end End of the directed interval.
     * @param xorMiMask Fill mask for the minuend.
     * @param xorSuMask Fill mask for the subtrahend.
     * @param op Set predicate applied to the two interior states.
     * @return True when the set predicate differs on the two sides of the edge.
     */
    bool ActiveOp(
        GraphSpanBase* start,
        GraphSpanBase* end,
        int            xorMiMask,
        int            xorSuMask,
        ContourPathOp  op);

    /**
     * @brief Determine whether crossing the span changes the binary fill result.
     * @param xorMiMask Fill mask for the minuend.
     * @param xorSuMask Fill mask for the subtrahend.
     * @param start Start of the directed interval.
     * @param end End of the directed interval.
     * @param op Set predicate applied to the two interior states.
     * @param sumMiWinding Running signed count for the minuend.
     * @param sumSuWinding Running signed count for the subtrahend.
     * @return True when the set predicate differs on the two sides of the edge.
     */
    bool ActiveOp(
        int            xorMiMask,
        int            xorSuMask,
        GraphSpanBase* start,
        GraphSpanBase* end,
        ContourPathOp  op,
        int*           sumMiWinding,
        int*           sumSuWinding);

    /**
     * @brief Determine whether crossing the span enters or leaves the filled region.
     * @param start Start of the directed interval.
     * @param end End of the directed interval.
     * @return True when crossing the edge changes interior membership.
     */
    bool ActiveWinding(GraphSpanBase* start, GraphSpanBase* end);

    /**
     * @brief Determine whether crossing the span enters or leaves the filled region.
     * @param start Start of the directed interval.
     * @param end End of the directed interval.
     * @param sumWinding Running signed count for this operand.
     * @return True when crossing the edge changes interior membership.
     */
    bool ActiveWinding(GraphSpanBase* start, GraphSpanBase* end, int* sumWinding);

    /**
     * @brief Register the conic.
     * @param pts Control points in path order.
     * @param weight Middle control weight, ignored for polynomial segments.
     * @param parent Owning interval collection.
     * @return Borrowed graph segment within the current operation.
     */
    GraphSegment* AddConic(FloatPoint pts[3], Scalar weight, GraphContour* parent) {
        Init(pts, weight, parent, ContourPath::CONIC_VERB);
        DCurve curve;
        curve.conic_.Set(pts, weight);
        curve.SetConicBounds(pts, weight, 0, 1, &bounds_);
        return this;
    }

    /**
     * @brief Register the cubic.
     * @param pts Control points in path order.
     * @param parent Owning interval collection.
     * @return Borrowed graph segment within the current operation.
     */
    GraphSegment* AddCubic(FloatPoint pts[4], GraphContour* parent) {
        Init(pts, 1, parent, ContourPath::CUBIC_VERB);
        DCurve curve;
        curve.cubic_.Set(pts);
        curve.SetCubicBounds(pts, 1, 0, 1, &bounds_);
        return this;
    }

    /**
     * @brief Emit the oriented portion between two split locations.
     * @param start Start of the directed interval.
     * @param end End of the directed interval.
     * @param path Source contour stream.
     * @return False if the selected boundary cannot be reconstructed.
     */
    bool AddCurveTo(const GraphSpanBase* start, const GraphSpanBase* end, ContourPathWriter* path)
        const;

    /**
     * @brief Register the end span.
     * @return Borrowed graph angle within the current operation.
     */
    GraphAngle* AddEndSpan() {
        GraphAngle* angle = this->GlobalState()->Allocator()->Make<GraphAngle>();
        angle->Set(&tail_, tail_.Prev());
        tail_.SetFromAngle(angle);
        return angle;
    }

    /**
     * @brief Extend the registry with an enlarged shared interval.
     * @param newT Parameter of the proposed split location.
     * @param test Candidate to compare with the current geometry.
     * @param startOver Whether to restart the current search.
     * @return True when the extended overlap was accepted.
     */
    bool AddExpanded(double newT, const GraphSpanBase* test, bool* startOver);

    /**
     * @brief Register the line.
     * @param pts Control points in path order.
     * @param parent Owning interval collection.
     * @return Borrowed graph segment within the current operation.
     */
    GraphSegment* AddLine(FloatPoint pts[2], GraphContour* parent) {
        Init(pts, 1, parent, ContourPath::LINE_VERB);
        bounds_.SetBounds({pts, 2});
        return this;
    }

    /**
     * @brief Register the start span.
     * @return Borrowed graph angle within the current operation.
     */
    GraphAngle* AddStartSpan() {
        GraphAngle* angle = this->GlobalState()->Allocator()->Make<GraphAngle>();
        angle->Set(&head_, head_.Next());
        head_.SetToAngle(angle);
        return angle;
    }

    /**
     * @brief Register the quadratic.
     * @param pts Control points in path order.
     * @param parent Owning interval collection.
     * @return Borrowed graph segment within the current operation.
     */
    GraphSegment* AddQuad(FloatPoint pts[3], GraphContour* parent) {
        Init(pts, 1, parent, ContourPath::QUAD_VERB);
        DCurve curve;
        curve.quad_.Set(pts);
        curve.SetQuadBounds(pts, 1, 0, 1, &bounds_);
        return this;
    }

    /**
     * @brief Insert or reuse a split location on the source edge.
     * @param t Normalized curve parameter.
     * @return Borrowed graph point parameter within the current operation.
     */
    GraphPtT* AddT(double t);

    /**
     * @brief Insert or reuse a split location on the source edge.
     * @param t Normalized curve parameter.
     * @param pt Candidate position in path coordinates.
     * @return Borrowed graph point parameter within the current operation.
     */
    GraphPtT* AddT(double t, const FloatPoint& pt);

    /**
     * @brief Read the axis-aligned enclosure in path units.
     * @return Borrowed axis-aligned enclosure in path units within this operation.
     */
    const GraphBounds& Bounds() const {
        return bounds_;
    }

    /**
     * @brief Increment the number of active elements.
     */
    void BumpCount() {
        ++count_;
    }

    /**
     * @brief Construct both directed incidences for each surviving span.
     */
    void CalcAngles();

    /**
     * @brief Detect a fragment whose controls have coalesced.
     * @param s First scalar operand.
     * @param e Second scalar operand.
     * @return Collapse status, including an error for an inconsistent interval.
     */
    GraphSpanBase::Collapsed CheckCollapse(double s, double e) const;

    /**
     * @brief Propagate the winding count across one directed span.
     * @param baseAngle Initial incidence for the angular walk.
     * @param nextAngle Next directed incidence in cyclic order.
     * @param includeType Winding contributions to consider during traversal.
     * @return True when the next count could be propagated.
     */
    static bool ComputeOneSum(
        const GraphAngle*       baseAngle,
        GraphAngle*             nextAngle,
        GraphAngle::IncludeType includeType);

    /**
     * @brief Propagate the winding count in reverse traversal order.
     * @param baseAngle Initial incidence for the angular walk.
     * @param nextAngle Next directed incidence in cyclic order.
     * @param includeType Winding contributions to consider during traversal.
     * @return True when the preceding count could be propagated.
     */
    static bool ComputeOneSumReverse(
        GraphAngle*             baseAngle,
        GraphAngle*             nextAngle,
        GraphAngle::IncludeType includeType);

    /**
     * @brief Propagate crossing counts around the incident angle ring.
     * @param start Start of the directed interval.
     * @param end End of the directed interval.
     * @param includeType Winding contributions to consider during traversal.
     * @return Signed crossing count or the unknown winding sentinel.
     */
    int ComputeSum(GraphSpanBase* start, GraphSpanBase* end, GraphAngle::IncludeType includeType);

    /**
     * @brief Discard every stored contact.
     */
    void ClearAll();

    /**
     * @brief Discard one contact from the active range.
     * @param span Split interval under consideration.
     */
    void ClearOne(GraphSpan* span);

    /**
     * @brief Clear the marker for a previously traversed branch.
     * @param span Split interval under consideration.
     */
    static void ClearVisited(GraphSpanBase* span);

    /**
     * @brief Check whether the candidate is inside the represented range.
     * @param newT Parameter of the proposed split location.
     * @return True when the supplied value lies in the represented range.
     */
    bool Contains(double newT) const;

    /**
     * @brief Read the owning contour.
     * @return Borrowed owning contour within this operation.
     */
    GraphContour* Contour() const {
        return contour_;
    }

    /**
     * @brief Read the number of active elements.
     * @return Number of active elements.
     */
    int Count() const {
        return count_;
    }

    /**
     * @brief Read the completion flag for boundary traversal.
     * @return True when no further traversal is required.
     */
    bool Done() const {
        return done_count_ == count_;
    }

    /**
     * @brief Read the completion flag for boundary traversal.
     * @param angle Incident direction at the junction.
     * @return True when no further traversal is required.
     */
    bool Done(const GraphAngle* angle) const {
        return angle->Start()->Starter(angle->End())->Done();
    }

    /**
     * @brief Evaluate the curve position in path coordinates.
     * @param mid Interior sample of the current interval.
     * @return Position in path coordinates.
     */
    DoublePoint DPtAtT(double mid) const {
        return (*kCurveDPointAtT[verb_])(pts_, weight_, mid);
    }

    /**
     * @brief Evaluate the curve tangent without normalizing its length.
     * @param mid Interior sample of the current interval.
     * @return Direction in path units.
     */
    DoubleVector DSlopeAtT(double mid) const {
        return (*kCurveDSlopeAtT[verb_])(pts_, weight_, mid);
    }

    /**
     * @brief Look up a previously created split at the candidate position.
     * @param t Normalized curve parameter.
     * @param opp Corresponding geometry on the other side of the contact.
     * @return Borrowed graph point parameter within the current operation.
     */
    const GraphPtT* Existing(double t, const GraphSegment* opp) const;

    /**
     * @brief Select the next boundary in angular order under the binary predicate.
     * @param chase Unfinished junctions to revisit after this branch.
     * @param nextStart Initial location of the next directed edge.
     * @param nextEnd Terminal location of the next directed edge.
     * @param unsortable Set if a junction has no consistent cyclic ordering.
     * @param simple Whether the continuation has a single possible exit.
     * @param op Set predicate applied to the two interior states.
     * @param xorMiMask Fill mask for the minuend.
     * @param xorSuMask Fill mask for the subtrahend.
     * @return Borrowed graph segment within the current operation.
     */
    GraphSegment* FindNextOp(
        Buffer<GraphSpanBase*>* chase,
        GraphSpanBase**         nextStart,
        GraphSpanBase**         nextEnd,
        bool*                   unsortable,
        bool*                   simple,
        ContourPathOp           op,
        int                     xorMiMask,
        int                     xorSuMask);

    /**
     * @brief Select the next boundary where signed winding crosses zero.
     * @param chase Unfinished junctions to revisit after this branch.
     * @param nextStart Initial location of the next directed edge.
     * @param nextEnd Terminal location of the next directed edge.
     * @param unsortable Set if a junction has no consistent cyclic ordering.
     * @return Borrowed graph segment within the current operation.
     */
    GraphSegment* FindNextWinding(
        Buffer<GraphSpanBase*>* chase,
        GraphSpanBase**         nextStart,
        GraphSpanBase**         nextEnd,
        bool*                   unsortable);

    /**
     * @brief Select the next unfinished interval with odd crossing parity.
     * @param nextStart Initial location of the next directed edge.
     * @param nextEnd Terminal location of the next directed edge.
     * @param unsortable Set if a junction has no consistent cyclic ordering.
     * @return Borrowed graph segment within the current operation.
     */
    GraphSegment* FindNextXor(GraphSpanBase** nextStart, GraphSpanBase** nextEnd, bool* unsortable);

    /**
     * @brief Locate a topmost unfinished span with unambiguous traversal order.
     * @param contourHead First contour in the current arrangement.
     * @return Borrowed graph span within the current operation.
     */
    GraphSpan* FindSortableTop(GraphContour* contourHead);

    /**
     * @brief Read the shared state of this operation.
     * @return Borrowed shared state of this operation within this operation.
     */
    GraphGlobalState* GlobalState() const;

    /**
     * @brief Read the first node in traversal order.
     * @return Borrowed first node in traversal order within this operation.
     */
    const GraphSpan* Head() const {
        return &head_;
    }

    /**
     * @brief Read the first node in traversal order.
     * @return Borrowed first node in traversal order within this operation.
     */
    GraphSpan* Head() {
        return &head_;
    }

    /**
     * @brief Initialize the state required before the first traversal.
     * @param pts Control points in path order.
     * @param weight Middle control weight, ignored for polynomial segments.
     * @param contour Contour owning the source edge.
     * @param verb Command selecting the curve degree and storage layout.
     */
    void Init(FloatPoint pts[], Scalar weight, GraphContour* contour, ContourPath::Verb verb);

    /**
     * @brief Place a candidate in geometric order and reconcile duplicate entries.
     * @param prev Predecessor in traversal order.
     * @return Borrowed graph span within the current operation.
     */
    GraphSpan* Insert(GraphSpan* prev) {
        GraphGlobalState* globalState = this->GlobalState();
        globalState->SetAllocatedOpSpan();
        GraphSpan*     result = globalState->Allocator()->Make<GraphSpan>();
        GraphSpanBase* next   = prev->Next();
        result->SetPrev(prev);
        prev->SetNext(result);

        result->SetNext(next);
        if (next) {
            next->SetPrev(result);
        }
        return result;
    }

    /**
     * @brief Test whether the geometry is close.
     * @param t Normalized curve parameter.
     * @param opp Corresponding geometry on the other side of the contact.
     * @return True when the geometry is close.
     */
    bool IsClose(double t, const GraphSegment* opp) const;

    /**
     * @brief Test whether the geometry is horizontal.
     * @return True when the geometry is horizontal.
     */
    bool IsHorizontal() const {
        return bounds_.top_ == bounds_.bottom_;
    }

    /**
     * @brief Test whether the geometry is simple.
     * @param end End of the directed interval.
     * @param step Signed increment in traversal order.
     * @return Borrowed graph segment within the current operation.
     */
    GraphSegment* IsSimple(GraphSpanBase** end, int* step) const {
        return NextChase(end, step, nullptr, nullptr);
    }

    /**
     * @brief Test the horizontal extent of a curve interval.
     * @return True when the interval has constant horizontal position.
     */
    bool IsVertical() const {
        return bounds_.left_ == bounds_.right_;
    }

    /**
     * @brief Test the horizontal extent of a curve interval.
     * @param start Start of the directed interval.
     * @param end End of the directed interval.
     * @return True when the interval has constant horizontal position.
     */
    bool IsVertical(GraphSpanBase* start, GraphSpanBase* end) const {
        return (*kCurveIsVertical[verb_])(pts_, weight_, start->T(), end->T());
    }

    /**
     * @brief Check whether crossing parity determines membership.
     * @return True when the fill convention counts crossings modulo two.
     */
    bool IsXor() const;

    /**
     * @brief Link the terminal vertex back to the start of the contour.
     * @param start Start of the directed interval.
     */
    void JoinEnds(GraphSegment* start) {
        tail_.PtT()->AddOpp(start->head_.PtT(), start->head_.PtT());
    }

    /**
     * @brief Read the last accepted path coordinate.
     * @return Borrowed last accepted path coordinate within this operation.
     */
    const FloatPoint& LastPt() const {
        return pts_[GraphVerbToPoints(verb_)];
    }

    /**
     * @brief Mark every remaining interval as consumed.
     */
    void MarkAllDone();

    /**
     * @brief Consume the current edge and continue along unambiguous junctions.
     * @param start Start of the directed interval.
     * @param end End of the directed interval.
     * @param found Indicates whether a matching entry was found.
     * @return True when all reachable unambiguous spans could be marked.
     */
    bool MarkAndChaseDone(GraphSpanBase* start, GraphSpanBase* end, GraphSpanBase** found);

    /**
     * @brief Carry signed crossing counts through unambiguous junctions.
     * @param start Start of the directed interval.
     * @param end End of the directed interval.
     * @param winding Signed crossing count for the current operand.
     * @param lastPtr Receives the final node in the chain.
     * @return True when crossing counts agree along the continuation.
     */
    bool MarkAndChaseWinding(
        GraphSpanBase*  start,
        GraphSpanBase*  end,
        int             winding,
        GraphSpanBase** lastPtr);

    /**
     * @brief Carry signed crossing counts through unambiguous junctions.
     * @param start Start of the directed interval.
     * @param end End of the directed interval.
     * @param winding Signed crossing count for the current operand.
     * @param oppWinding Signed crossing count for the other operand.
     * @param lastPtr Receives the final node in the chain.
     * @return True when crossing counts agree along the continuation.
     */
    bool MarkAndChaseWinding(
        GraphSpanBase*  start,
        GraphSpanBase*  end,
        int             winding,
        int             oppWinding,
        GraphSpanBase** lastPtr);

    /**
     * @brief Carry winding counts to the next angular incidence.
     * @param maxWinding Largest signed crossing count encountered so far.
     * @param sumWinding Running signed count for this operand.
     * @param angle Incident direction at the junction.
     * @param result Destination for the selected candidate.
     * @return True when winding propagation succeeded at the junction.
     */
    bool MarkAngle(int maxWinding, int sumWinding, const GraphAngle* angle, GraphSpanBase** result);

    /**
     * @brief Carry winding counts to the next angular incidence.
     * @param maxWinding Largest signed crossing count encountered so far.
     * @param sumWinding Running signed count for this operand.
     * @param oppMaxWinding Largest signed crossing count for the opposite input.
     * @param oppSumWinding Running signed count for the opposite operand.
     * @param angle Incident direction at the junction.
     * @param result Destination for the selected candidate.
     * @return True when winding propagation succeeded at the junction.
     */
    bool MarkAngle(
        int               maxWinding,
        int               sumWinding,
        int               oppMaxWinding,
        int               oppSumWinding,
        const GraphAngle* angle,
        GraphSpanBase**   result);

    /**
     * @brief Mark the selected span as consumed.
     * @param span Split interval under consideration.
     */
    void MarkDone(GraphSpan* span);

    /**
     * @brief Store the classified counts on the directed interval.
     * @param span Split interval under consideration.
     * @param winding Signed crossing count for the current operand.
     * @return True when the supplied count agrees with the existing classification.
     */
    bool MarkWinding(GraphSpan* span, int winding);

    /**
     * @brief Store the classified counts on the directed interval.
     * @param span Split interval under consideration.
     * @param winding Signed crossing count for the current operand.
     * @param oppWinding Signed crossing count for the other operand.
     * @return True when the supplied count agrees with the existing classification.
     */
    bool MarkWinding(GraphSpan* span, int winding, int oppWinding);

    /**
     * @brief Compare a candidate with the current contact.
     * @param base Reference crossing used to classify subsequent hits.
     * @param testParent Owning collection of the test interval.
     * @param testT Parameter of the comparison point.
     * @param testPt Candidate point in path coordinates.
     * @return True when the candidate agrees with the stored contact.
     */
    bool Match(
        const GraphPtT*     base,
        const GraphSegment* testParent,
        double              testT,
        const FloatPoint&   testPt) const;

    /**
     * @brief Detect shared intervals implied by adjacent contacts.
     * @return True when additional shared intervals were inferred.
     */
    bool MissingCoincidence();

    /**
     * @brief Combine multiple parameter records at one geometric location.
     * @return True when multiple contacts could be aligned.
     */
    bool MoveMultiples();

    /**
     * @brief Reconcile neighboring split locations within numerical precision.
     * @return True when adjacent contacts could be reconciled.
     */
    bool MoveNearby();

    /**
     * @brief Read the next link in traversal order.
     * @return Borrowed next link in traversal order within this operation.
     */
    GraphSegment* Next() const {
        return next_;
    }

    /**
     * @brief Follow the next unambiguous continuation of the span.
     * @param startPtr Start location updated as traversal advances.
     * @param stepPtr Receives the selected traversal direction.
     * @param minPtr Receives the position of the minimum.
     * @param last Final candidate in traversal order.
     * @return Borrowed graph segment within the current operation.
     */
    GraphSegment* NextChase(
        GraphSpanBase** startPtr,
        int*            stepPtr,
        GraphSpan**     minPtr,
        GraphSpanBase** last) const;

    /**
     * @brief Read the second-operand flag.
     * @return True when the edge belongs to the second input.
     */
    bool Operand() const;

    /**
     * @brief Determine the signed contribution from the opposite operand.
     * @param start Start of the directed interval.
     * @param end End of the directed interval.
     * @return Signed change in the other winding count.
     */
    static int OppSign(const GraphSpanBase* start, const GraphSpanBase* end) {
        int result =
            start->T() < end->T() ? -start->UpCast()->OppValue() : end->UpCast()->OppValue();
        return result;
    }

    /**
     * @brief Read the parity flag of the other operand.
     * @return True when the other operand uses parity.
     */
    bool OppXor() const;

    /**
     * @brief Read the previous link in traversal order.
     * @return Borrowed previous link in traversal order within this operation.
     */
    const GraphSegment* Prev() const {
        return prev_;
    }

    /**
     * @brief Evaluate the curve at a normalized parameter.
     * @param mid Interior sample of the current interval.
     * @return Position in path coordinates.
     */
    FloatPoint PtAtT(double mid) const {
        return (*kCurvePointAtT[verb_])(pts_, weight_, mid);
    }

    /**
     * @brief Read the controls in increasing parameter order.
     * @return Borrowed controls in increasing parameter order within this operation.
     */
    const FloatPoint* Pts() const {
        return pts_;
    }

    /**
     * @brief Reject controls occupying disjoint regions.
     * @param span Split interval under consideration.
     * @param test Candidate to compare with the current geometry.
     * @return True when the control bounds exclude contact.
     */
    bool PtsDisjoint(const GraphPtT& span, const GraphPtT& test) const {
        return PtsDisjoint(span.t_, span.pt_, test.t_, test.pt_);
    }

    /**
     * @brief Reject controls occupying disjoint regions.
     * @param span Split interval under consideration.
     * @param t Normalized curve parameter.
     * @param pt Candidate position in path coordinates.
     * @return True when the control bounds exclude contact.
     */
    bool PtsDisjoint(const GraphPtT& span, double t, const FloatPoint& pt) const {
        return PtsDisjoint(span.t_, span.pt_, t, pt);
    }

    /**
     * @brief Reject controls occupying disjoint regions.
     * @param t1 First curve parameter.
     * @param pt1 First control of the candidate edge.
     * @param t2 Second curve parameter.
     * @param pt2 Second control of the candidate edge.
     * @return True when the control bounds exclude contact.
     */
    bool PtsDisjoint(double t1, const FloatPoint& pt1, double t2, const FloatPoint& pt2) const;

    /**
     * @brief Accumulate eligible crossings of the winding probe.
     * @param base Reference crossing used to classify subsequent hits.
     * @param dir Direction used to probe the arrangement.
     * @param hits Linked list of crossings on the current ray.
     * @param allocator Storage retained until the operation ends.
     */
    void RayCheck(const GraphRayHit& base, GraphRayDir dir, GraphRayHit** hits, Arena* allocator);

    /**
     * @brief Detach a no-longer-needed interval from the active chain.
     * @param span Split interval under consideration.
     */
    void Release(const GraphSpan* span);

    /**
     * @brief Reset the marker for a previously traversed branch.
     */
    void ResetVisited() {
        visited_ = false;
    }

    /**
     * @brief Record the owning contour.
     * @param contour Contour owning the source edge.
     */
    void SetContour(GraphContour* contour) {
        contour_ = contour;
    }

    /**
     * @brief Record the next link in traversal order.
     * @param next Successor in traversal order.
     */
    void SetNext(GraphSegment* next) {
        next_ = next;
    }

    /**
     * @brief Record the previous link in traversal order.
     * @param prev Predecessor in traversal order.
     */
    void SetPrev(GraphSegment* prev) {
        prev_ = prev;
    }

    /**
     * @brief Initialize the crossing count for a span with unknown winding.
     * @param start Start of the directed interval.
     * @param end End of the directed interval.
     * @param maxWinding Largest signed crossing count encountered so far.
     * @param sumWinding Running signed count for this operand.
     */
    void SetUpWinding(GraphSpanBase* start, GraphSpanBase* end, int* maxWinding, int* sumWinding) {
        int deltaSum = SpanSign(start, end);
        *maxWinding  = *sumWinding;
        if (*sumWinding == kMinS32) {
            return;
        }
        *sumWinding -= deltaSum;
    }

    /**
     * @brief Initialize the crossing counts for both operands.
     * @param start Start of the directed interval.
     * @param end End of the directed interval.
     * @param sumMiWinding Running signed count for the minuend.
     * @param maxWinding Largest signed crossing count encountered so far.
     * @param sumWinding Running signed count for this operand.
     */
    void SetUpWindings(
        GraphSpanBase* start,
        GraphSpanBase* end,
        int*           sumMiWinding,
        int*           maxWinding,
        int*           sumWinding);

    /**
     * @brief Initialize the crossing counts for both operands.
     * @param start Start of the directed interval.
     * @param end End of the directed interval.
     * @param sumMiWinding Running signed count for the minuend.
     * @param sumSuWinding Running signed count for the subtrahend.
     * @param maxWinding Largest signed crossing count encountered so far.
     * @param sumWinding Running signed count for this operand.
     * @param oppMaxWinding Largest signed crossing count for the opposite input.
     * @param oppSumWinding Running signed count for the opposite operand.
     */
    void SetUpWindings(
        GraphSpanBase* start,
        GraphSpanBase* end,
        int*           sumMiWinding,
        int*           sumSuWinding,
        int*           maxWinding,
        int*           sumWinding,
        int*           oppMaxWinding,
        int*           oppSumWinding);

    /**
     * @brief Establish the cyclic order of the incident half-edges.
     * @return True when each incident edge was placed in cyclic order.
     */
    bool SortAngles();

    /**
     * @brief Test whether neighboring intervals can share a split location.
     * @param refSpan Reference interval for the comparison.
     * @param checkSpan Interval to test for participation in the overlap.
     * @param found Indicates whether a matching entry was found.
     * @return True when the intervals are close enough to test for merging.
     */
    bool SpansNearby(const GraphSpanBase* refSpan, const GraphSpanBase* checkSpan, bool* found)
        const;

    /**
     * @brief Determine the signed contribution in traversal order.
     * @param start Start of the directed interval.
     * @param end End of the directed interval.
     * @return Signed change for this traversal direction.
     */
    static int SpanSign(const GraphSpanBase* start, const GraphSpanBase* end) {
        int result =
            start->T() < end->T() ? -start->UpCast()->WindValue() : end->UpCast()->WindValue();
        return result;
    }

    /**
     * @brief Select the directed incidence corresponding to a span.
     * @param start Start of the directed interval.
     * @param end End of the directed interval.
     * @return Borrowed graph angle within the current operation.
     */
    GraphAngle* SpanToAngle(GraphSpanBase* start, GraphSpanBase* end) {
        return start->T() < end->T() ? start->UpCast()->ToAngle() : start->FromAngle();
    }

    /**
     * @brief Restrict the Bézier controls to the requested parameter interval.
     * @param start Start of the directed interval.
     * @param end End of the directed interval.
     * @param edge Directed fragment between the selected locations.
     * @return True when the interval produced a usable fragment.
     */
    bool SubDivide(const GraphSpanBase* start, const GraphSpanBase* end, DCurve* edge) const;

    /**
     * @brief Read the last node in traversal order.
     * @return Borrowed last node in traversal order within this operation.
     */
    const GraphSpanBase* Tail() const {
        return &tail_;
    }

    /**
     * @brief Read the last node in traversal order.
     * @return Borrowed last node in traversal order within this operation.
     */
    GraphSpanBase* Tail() {
        return &tail_;
    }

    /**
     * @brief Compare intermediate positions between matching endpoints.
     * @param priorPtT Previous vertex and its parameter.
     * @param ptT Position paired with its source parameter.
     * @param prior Preceding candidate in traversal order.
     * @param spanBase Split location shared by incident intervals.
     * @param opp Corresponding geometry on the other side of the contact.
     * @return True when the intervening curve portions overlap.
     */
    bool TestForCoincidence(
        const GraphPtT*      priorPtT,
        const GraphPtT*      ptT,
        const GraphSpanBase* prior,
        const GraphSpanBase* spanBase,
        const GraphSegment*  opp) const;

    /**
     * @brief Find an interval that has not yet been consumed.
     * @return Borrowed graph span within the current operation.
     */
    GraphSpan* UndoneSpan();

    /**
     * @brief Recompute the opposite winding.
     * @param start Start of the directed interval.
     * @param end End of the directed interval.
     * @return Opposite winding after crossing the directed interval.
     */
    int UpdateOppWinding(const GraphSpanBase* start, const GraphSpanBase* end) const;

    /**
     * @brief Recompute the opposite winding.
     * @param angle Incident direction at the junction.
     * @return Opposite winding after crossing the directed interval.
     */
    int UpdateOppWinding(const GraphAngle* angle) const;

    /**
     * @brief Propagate the opposite count against the edge direction.
     * @param angle Incident direction at the junction.
     * @return Opposite winding after crossing in reverse.
     */
    int UpdateOppWindingReverse(const GraphAngle* angle) const;

    /**
     * @brief Recompute the winding.
     * @param start Start of the directed interval.
     * @param end End of the directed interval.
     * @return Signed winding after crossing the directed interval.
     */
    int UpdateWinding(GraphSpanBase* start, GraphSpanBase* end);

    /**
     * @brief Recompute the winding.
     * @param angle Incident direction at the junction.
     * @return Signed winding after crossing the directed interval.
     */
    int UpdateWinding(GraphAngle* angle);

    /**
     * @brief Propagate the signed count against the edge direction.
     * @param angle Incident direction at the junction.
     * @return Signed winding after crossing in reverse.
     */
    int UpdateWindingReverse(const GraphAngle* angle);

    /**
     * @brief Choose which adjacent face supplies the propagated count.
     * @param outerWinding Signed count on the outer face.
     * @param innerWinding Signed count on the inner face.
     * @return True when the inner count should seed the next edge.
     */
    static bool UseInnerWinding(int outerWinding, int innerWinding);

    /**
     * @brief Read the command selecting the curve degree.
     * @return Command selecting the curve degree.
     */
    ContourPath::Verb Verb() const {
        return verb_;
    }

    /*
     * look for two different spans that point to the same opposite segment
     */

    /**
     * @brief Read the marker for a previously traversed branch.
     * @return True if already marked before this call.
     */
    bool Visited() {
        if (!visited_) {
            visited_ = true;
            return false;
        }
        return true;
    }

    /**
     * @brief Read the middle control weight for a rational quadratic.
     * @return Middle control weight for a rational quadratic.
     */
    Scalar Weight() const {
        return weight_;
    }

    /**
     * @brief Locate the interval contributing a ray crossing.
     * @param tHit Parameter of the ray crossing.
     * @return Borrowed graph span within the current operation.
     */
    GraphSpan* WindingSpanAtT(double tHit);

    /**
     * @brief Read the accumulated signed crossing count.
     * @param angle Incident direction at the junction.
     * @return Accumulated signed crossing count.
     */
    int WindSum(const GraphAngle* angle) const;

private:

    /*
     * the head span always has its t set to zero
     */

    /**
     * @brief First node in traversal order.
     */
    GraphSpan head_;

    /*
     * the tail span always has its t set to one
     */

    /**
     * @brief Last node in traversal order.
     */
    GraphSpanBase tail_;

    /**
     * @brief Parent chain of source edges.
     */
    GraphContour* contour_;

    /*
     * forward-only linked list used by contour to walk the segments
     */

    /**
     * @brief Successor in traversal order.
     */
    GraphSegment* next_;

    /**
     * @brief Predecessor in traversal order.
     */
    const GraphSegment* prev_;

    /*
     * pointer into array of points owned by edge builder that may be tweaked
     */

    /**
     * @brief Controls in increasing parameter order.
     */
    FloatPoint* pts_;

    /*
     * tight bounds
     */

    /**
     * @brief Conservative spatial extent in path coordinates.
     */
    GraphBounds bounds_;

    /**
     * @brief Rational weight used only for conic segments.
     */
    Scalar weight_;

    /*
     * number of spans (one for a non-intersecting segment)
     */

    /**
     * @brief Number of live elements in this chain.
     */
    int count_;

    /*
     * number of processed spans (zero initially)
     */

    /**
     * @brief Number of intervals already consumed.
     */
    int done_count_;

    /**
     * @brief Command selecting the active curve representation.
     */
    ContourPath::Verb verb_;

    /*
     * used by missing coincidence check
     */

    /**
     * @brief Traversal marker used to avoid revisiting the same branch.
     */
    bool visited_;
};

}

#endif
