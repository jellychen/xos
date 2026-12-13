/**
 * @file junction.cc
 * @brief Resolve winding and outstanding branches at contour junctions.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "junction.h"
#include "../storage.h"
#include "angle.h"
#include "coincidence.h"
#include "contour.h"
#include "segment.h"
#include "span.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Recover the incoming signed crossing count at a junction.
 * @param start Start of the directed interval.
 * @param end End of the directed interval.
 * @param windingPtr Receives the signed count at the incident direction.
 * @param sortablePtr Receives whether the junction has a consistent order.
 * @return Borrowed graph angle within the current operation.
 */
const GraphAngle*
AngleWinding(GraphSpanBase* start, GraphSpanBase* end, int* windingPtr, bool* sortablePtr) {
    /*
     * find first angle, initialize winding to computed wind_sum_
     */
    GraphSegment*     segment = start->Segment();
    const GraphAngle* angle   = segment->SpanToAngle(start, end);
    if (!angle) {
        *windingPtr = kMinS32;
        return nullptr;
    }
    bool              computeWinding = false;
    const GraphAngle* firstAngle     = angle;
    bool              loop           = false;
    bool              unorderable    = false;
    int               winding        = kMinS32;
    do {
        angle = angle->Next();
        if (!angle) {
            return nullptr;
        }
        unorderable |= angle->Unorderable();
        if ((computeWinding = unorderable || (angle == firstAngle && loop))) {
            /*
             * if we get here, there's no winding, loop is unorderable
             */
            break;
        }
        loop |= angle == firstAngle;
        segment = angle->Segment();
        winding = segment->WindSum(angle);
    } while (winding == kMinS32);

    /*
     * if the angle loop contains an unorderable span, the angle order may be useless
     * directly compute the winding in this case for each span
     */
    if (computeWinding) {
        firstAngle = angle;
        winding    = kMinS32;
        do {
            GraphSpanBase* startSpan   = angle->Start();
            GraphSpanBase* endSpan     = angle->End();
            GraphSpan*     lesser      = startSpan->Starter(endSpan);
            int            testWinding = lesser->WindSum();
            if (testWinding == kMinS32) {
                testWinding = lesser->ComputeWindSum();
            }
            if (testWinding != kMinS32) {
                segment = angle->Segment();
                winding = testWinding;
            }
            angle = angle->Next();
        } while (angle != firstAngle);
    }
    *sortablePtr = !unorderable;
    *windingPtr  = winding;
    return angle;
}

/**
 * @brief Locate an unfinished interval when geometric ordering is ambiguous.
 * @param contourHead First contour in the current arrangement.
 * @return Borrowed graph span within the current operation.
 */
GraphSpan* FindUndone(GraphContourHead* contourHead) {
    GraphContour* contour = contourHead;
    do {
        if (contour->Done()) {
            continue;
        }
        GraphSpan* result = contour->UndoneSpan();
        if (result) {
            return result;
        }
    } while ((contour = contour->Next()));
    return nullptr;
}

/**
 * @brief Resume a pending branch in the unary boundary walk.
 * @param chase Unfinished junctions to revisit after this branch.
 * @param startPtr Start location updated as traversal advances.
 * @param endPtr End location updated as traversal advances.
 * @return Borrowed graph segment within the current operation.
 */
GraphSegment*
FindChase(Buffer<GraphSpanBase*>* chase, GraphSpanBase** startPtr, GraphSpanBase** endPtr) {
    while (!chase->empty()) {
        GraphSpanBase* span = chase->back();
        chase->pop_back();
        GraphSegment* segment = span->Segment();
        *startPtr             = span->PtT()->Next()->Span();
        bool done             = true;
        *endPtr               = nullptr;
        if (GraphAngle* last = segment->ActiveAngle(*startPtr, startPtr, endPtr, &done)) {
            *startPtr        = last->Start();
            *endPtr          = last->End();
            *chase->Append() = span;
            return last->Segment();
        }
        if (done) {
            continue;
        }

        /*
         * find first angle, initialize winding to computed wind sum
         */
        int               winding;
        bool              sortable;
        const GraphAngle* angle = AngleWinding(*startPtr, *endPtr, &winding, &sortable);
        if (!angle) {
            return nullptr;
        }
        if (winding == kMinS32) {
            continue;
        }
        int sumWinding = 0;
        if (sortable) {
            segment    = angle->Segment();
            sumWinding = segment->UpdateWindingReverse(angle);
        }
        GraphSegment*     first      = nullptr;
        const GraphAngle* firstAngle = angle;
        while ((angle = angle->Next()) != firstAngle) {
            segment                   = angle->Segment();
            GraphSpanBase* start      = angle->Start();
            GraphSpanBase* end        = angle->End();
            int            maxWinding = 0;
            if (sortable) {
                segment->SetUpWinding(start, end, &maxWinding, &sumWinding);
            }
            if (!segment->Done(angle)) {
                if (!first && (sortable || start->Starter(end)->WindSum() != kMinS32)) {
                    first     = segment;
                    *startPtr = start;
                    *endPtr   = end;
                }

                /*
                 * OPTIMIZATION: should this also add to the chase?
                 */
                if (sortable) {
                    /*
                     * TODO: add error handling
                     */
                    (segment->MarkAngle(maxWinding, sumWinding, angle, nullptr));
                }
            }
        }
        if (first) {
            *chase->Append() = span;
            return first;
        }
    }
    return nullptr;
}

/**
 * @brief Order live contours by their upper bounds for the intersection sweep.
 * @param contourList Sorted chain of contours for this operation.
 * @param evenOdd Whether the first input uses crossing parity.
 * @param oppEvenOdd Whether the second input uses crossing parity.
 * @return True when at least one live contour remains.
 */
bool SortContourList(GraphContourHead** contourList, bool evenOdd, bool oppEvenOdd) {
    Buffer<GraphContour*> list;
    GraphContour*         contour = *contourList;
    do {
        if (contour->Count()) {
            contour->SetOppXor(contour->Operand() ? evenOdd : oppEvenOdd);
            *list.Append() = contour;
        }
    } while ((contour = contour->Next()));
    int count = list.size();
    if (!count) {
        return false;
    }
    if (count > 1) {
        TQSort<GraphContour>(list.begin(), list.end());
    }
    contour                       = list[0];
    GraphContourHead* contourHead = static_cast<GraphContourHead*>(contour);
    contour->GlobalState()->SetContourHead(contourHead);
    *contourList = contourHead;
    for (int index = 1; index < count; ++index) {
        GraphContour* next = list[index];
        contour->SetNext(next);
        contour = next;
    }
    contour->SetNext(nullptr);
    return true;
}

/**
 * @brief Construct both directed incidences for each surviving span.
 * @param contourList Sorted chain of contours for this operation.
 */
static void CalcAngles(GraphContourHead* contourList) {
    GraphContour* contour = contourList;
    do {
        contour->CalcAngles();
    } while ((contour = contour->Next()));
}

/**
 * @brief Detect shared intervals implied by adjacent contacts.
 * @param contourList Sorted chain of contours for this operation.
 * @return True when additional shared intervals were inferred.
 */
static bool MissingCoincidence(GraphContourHead* contourList) {
    GraphContour* contour = contourList;
    bool          result  = false;
    do {
        result |= contour->MissingCoincidence();
    } while ((contour = contour->Next()));
    return result;
}

/**
 * @brief Combine multiple parameter records at one geometric location.
 * @param contourList Sorted chain of contours for this operation.
 * @return True when multiple contacts could be aligned.
 */
static bool MoveMultiples(GraphContourHead* contourList) {
    GraphContour* contour = contourList;
    do {
        if (!contour->MoveMultiples()) {
            return false;
        }
    } while ((contour = contour->Next()));
    return true;
}

/**
 * @brief Reconcile neighboring split locations within numerical precision.
 * @param contourList Sorted chain of contours for this operation.
 * @return True when adjacent contacts could be reconciled.
 */
static bool MoveNearby(GraphContourHead* contourList) {
    GraphContour* contour = contourList;
    do {
        if (!contour->MoveNearby()) {
            return false;
        }
    } while ((contour = contour->Next()));
    return true;
}

/**
 * @brief Establish the cyclic order of the incident half-edges.
 * @param contourList Sorted chain of contours for this operation.
 * @return True when each incident edge was placed in cyclic order.
 */
static bool SortAngles(GraphContourHead* contourList) {
    GraphContour* contour = contourList;
    do {
        if (!contour->SortAngles()) {
            return false;
        }
    } while ((contour = contour->Next()));
    return true;
}

/**
 * @brief Align shared endpoints before transferring winding across overlaps.
 * @param contourList Sorted chain of contours for this operation.
 * @param coincidence Shared registry of overlapping segments.
 * @return False if the selected boundary cannot be reconstructed.
 */
bool HandleCoincidence(GraphContourHead* contourList, GraphCoincidence* coincidence) {
    GraphGlobalState* globalState = contourList->GlobalState();

    /*
     * match up points within the coincident runs
     */
    if (!coincidence->AddExpanded()) {
        return false;
    }

    /*
     * combine t values when multiple intersections occur on some segments but not others
     */
    if (!MoveMultiples(contourList)) {
        return false;
    }

    /*
     * move t values and points together to eliminate small/tiny gaps
     */
    if (!MoveNearby(contourList)) {
        return false;
    }

    /*
     * add coincidence formed by pairing on curve points and endpoints
     */
    coincidence->CorrectEnds();
    if (!coincidence->AddEndMovedSpans()) {
        return false;
    }
    const int kSafetyCount = 3;
    int       safetyHatch  = kSafetyCount;

    /*
     * look for coincidence present in A-B and A-C but missing in B-C
     */
    do {
        bool added;
        if (!coincidence->AddMissing(&added)) {
            return false;
        }
        if (!added) {
            break;
        }
        if (!--safetyHatch) {
            return false;
        }
        MoveNearby(contourList);
    } while (true);

    /*
     * check to see if, loosely, coincident ranges may be expanded
     */
    if (coincidence->Expand()) {
        bool added;
        if (!coincidence->AddMissing(&added)) {
            return false;
        }
        if (!coincidence->AddExpanded()) {
            return false;
        }
        if (!MoveMultiples(contourList)) {
            return false;
        }
        MoveNearby(contourList);
    }

    /*
     * the expanded ranges may not align -- add the missing spans
     */
    if (!coincidence->AddExpanded()) {
        return false;
    }

    /*
     * mark spans of coincident segments as coincident
     */
    coincidence->Mark();

    /*
     * look for coincidence lines and curves undetected by intersection
     */
    if (MissingCoincidence(contourList)) {
        (void)coincidence->Expand();
        if (!coincidence->AddExpanded()) {
            return false;
        }
        if (!coincidence->Mark()) {
            return false;
        }
    } else {
        (void)coincidence->Expand();
    }
    (void)coincidence->Expand();
    GraphCoincidence overlaps(globalState);
    safetyHatch = kSafetyCount;
    do {
        GraphCoincidence* pairs = overlaps.IsEmpty() ? coincidence : &overlaps;

        /*
         * adjust the winding value to account for coincident edges
         */
        if (!pairs->Apply()) {
            return false;
        }

        /*
         * For each coincident pair that overlaps another, when the receivers (the 1st of the pair)
         * are different, construct a new pair to resolve their mutual span
         */
        if (!pairs->FindOverlaps(&overlaps)) {
            return false;
        }
        if (!--safetyHatch) {
            return false;
        }
    } while (!overlaps.IsEmpty());
    CalcAngles(contourList);
    if (!SortAngles(contourList)) {
        return false;
    }

    return true;
}

}
