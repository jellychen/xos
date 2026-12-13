/**
 * @file walk.cc
 * @brief Select directed edges on the boundary of a two-operand result.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "../curve/arithmetic.h"
#include "../storage.h"
#include "add-intersections.h"
#include "angle.h"
#include "coincidence.h"
#include "contour.h"
#include "junction.h"
#include "path-writer.h"
#include "segment.h"
#include "span.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Resume a pending branch with both operand windings.
 * @param chase Unfinished junctions to revisit after this branch.
 * @param startPtr Start location updated as traversal advances.
 * @param endPtr End location updated as traversal advances.
 * @param result Destination for the selected candidate.
 * @return True when pending continuations could be inspected without a graph error.
 */
static bool FindChaseOp(
    Buffer<GraphSpanBase*>& chase,
    GraphSpanBase**         startPtr,
    GraphSpanBase**         endPtr,
    GraphSegment**          result) {
    while (!chase.empty()) {
        GraphSpanBase* span = chase.back();
        chase.pop_back();
        *startPtr             = span->PtT()->Prev()->Span();
        GraphSegment* segment = (*startPtr)->Segment();
        bool          done    = true;
        *endPtr               = nullptr;
        if (GraphAngle* last = segment->ActiveAngle(*startPtr, startPtr, endPtr, &done)) {
            *startPtr       = last->Start();
            *endPtr         = last->End();
            *chase.Append() = span;
            *result         = last->Segment();
            return true;
        }
        if (done) {
            continue;
        }
        int               winding;
        bool              sortable;
        const GraphAngle* angle = AngleWinding(*startPtr, *endPtr, &winding, &sortable);
        if (!angle) {
            *result = nullptr;
            return true;
        }
        if (winding == kMinS32) {
            continue;
        }
        int sumMiWinding, sumSuWinding;
        if (sortable) {
            segment      = angle->Segment();
            sumMiWinding = segment->UpdateWindingReverse(angle);
            if (sumMiWinding == kMinS32) {
                *result = nullptr;
                return true;
            }
            sumSuWinding = segment->UpdateOppWindingReverse(angle);
            if (sumSuWinding == kMinS32) {
                *result = nullptr;
                return true;
            }
            if (segment->Operand()) {
                using std::swap;
                swap(sumMiWinding, sumSuWinding);
            }
        }
        GraphSegment*     first      = nullptr;
        const GraphAngle* firstAngle = angle;
        while ((angle = angle->Next()) != firstAngle) {
            segment                   = angle->Segment();
            GraphSpanBase* start      = angle->Start();
            GraphSpanBase* end        = angle->End();
            int            maxWinding = 0, sumWinding = 0, oppMaxWinding = 0, oppSumWinding = 0;
            if (sortable) {
                segment->SetUpWindings(
                    start,
                    end,
                    &sumMiWinding,
                    &sumSuWinding,
                    &maxWinding,
                    &sumWinding,
                    &oppMaxWinding,
                    &oppSumWinding);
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
                    if (!segment->MarkAngle(
                            maxWinding, sumWinding, oppMaxWinding, oppSumWinding, angle, nullptr)) {
                        return false;
                    }
                }
            }
        }
        if (first) {
            *chase.Append() = span;
            *result         = first;
            return true;
        }
    }
    *result = nullptr;
    return true;
}

/**
 * @brief Follow directed spans whose two adjacent faces differ under the set predicate.
 * @param contourList Sorted chain of contours for this operation.
 * @param op Set predicate applied to the two interior states.
 * @param xorMask Winding mask for the first operand.
 * @param xorOpMask Winding mask for the second operand.
 * @param writer Receives oriented output contours.
 * @return False if the selected boundary cannot be reconstructed.
 * @throws std::bad_alloc If scratch or command storage cannot grow.
 */
bool WalkPair(
    GraphContourHead*   contourList,
    const ContourPathOp op,
    const int           xorMask,
    const int           xorOpMask,
    ContourPathWriter*  writer) {
    bool unsortable = false;
    bool lastSimple = false;
    bool simple     = false;
    do {
        GraphSpan* span = FindSortableTop(contourList);
        if (!span) {
            break;
        }
        GraphSegment*          current = span->Segment();
        GraphSpanBase*         start   = span->Next();
        GraphSpanBase*         end     = span;
        Buffer<GraphSpanBase*> chase;
        do {
            if (current->ActiveOp(start, end, xorMask, xorOpMask, op)) {
                do {
                    if (!unsortable && current->Done()) {
                        break;
                    }

                    GraphSpanBase* nextStart = start;
                    GraphSpanBase* nextEnd   = end;
                    lastSimple               = simple;
                    GraphSegment* next       = current->FindNextOp(
                        &chase, &nextStart, &nextEnd, &unsortable, &simple, op, xorMask, xorOpMask);
                    if (!next) {
                        if (!unsortable && writer->HasMove() &&
                            current->Verb() != ContourPath::LINE_VERB && !writer->IsClosed()) {
                            if (!current->AddCurveTo(start, end, writer)) {
                                return false;
                            }
                        } else if (lastSimple) {
                            if (!current->AddCurveTo(start, end, writer)) {
                                return false;
                            }
                        }
                        break;
                    }
                    if (!current->AddCurveTo(start, end, writer)) {
                        return false;
                    }
                    current = next;
                    start   = nextStart;
                    end     = nextEnd;
                } while (!writer->IsClosed() && (!unsortable || !start->Starter(end)->Done()));
                if (current->ActiveWinding(start, end) && !writer->IsClosed()) {
                    GraphSpan* spanStart = start->Starter(end);
                    if (!spanStart->Done()) {
                        if (!current->AddCurveTo(start, end, writer)) {
                            return false;
                        }
                        current->MarkDone(spanStart);
                    }
                }
                writer->FinishContour();
            } else {
                GraphSpanBase* last;
                if (!current->MarkAndChaseDone(start, end, &last)) {
                    return false;
                }
                if (last && !last->Chased()) {
                    last->SetChased(true);

                    *chase.Append() = last;
                }
            }
            if (!FindChaseOp(chase, &start, &end, &current)) {
                return false;
            }

            if (!current) {
                break;
            }
        } while (true);
    } while (true);
    return true;
}

}
