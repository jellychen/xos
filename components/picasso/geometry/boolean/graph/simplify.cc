/**
 * @file simplify.cc
 * @brief Traverse a single operand with nonzero or even-odd filling.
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
#include "coincidence.h"
#include "contour.h"
#include "junction.h"
#include "path-writer.h"
#include "segment.h"
#include "span.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Trace the boundary separating zero and nonzero winding regions.
 * @param contourList Sorted chain of contours for this operation.
 * @param writer Receives oriented output contours.
 * @return False if the selected boundary cannot be reconstructed.
 * @throws std::bad_alloc If scratch or command storage cannot grow.
 */
bool WalkWinding(GraphContourHead* contourList, ContourPathWriter* writer) {
    bool unsortable = false;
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
            if (current->ActiveWinding(start, end)) {
                do {
                    if (!unsortable && current->Done()) {
                        break;
                    }

                    GraphSpanBase* nextStart = start;
                    GraphSpanBase* nextEnd   = end;
                    GraphSegment*  next =
                        current->FindNextWinding(&chase, &nextStart, &nextEnd, &unsortable);
                    if (!next) {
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
            current = FindChase(&chase, &start, &end);

            if (!current) {
                break;
            }
        } while (true);
    } while (true);
    return true;
}

/*
 * returns true if all edges were processed
 */

/**
 * @brief Trace boundary changes using only crossing parity.
 * @param contourList Sorted chain of contours for this operation.
 * @param writer Receives oriented output contours.
 * @return False if the selected boundary cannot be reconstructed.
 * @throws std::bad_alloc If scratch or command storage cannot grow.
 */
bool WalkParity(GraphContourHead* contourList, ContourPathWriter* writer) {
    bool unsortable = false;
    int  safetyNet  = 1000000;
    do {
        GraphSpan* span = FindUndone(contourList);
        if (!span) {
            break;
        }
        GraphSegment*  current = span->Segment();
        GraphSpanBase* start   = span->Next();
        GraphSpanBase* end     = span;
        do {
            if (--safetyNet < 0) {
                return false;
            }
            if (!unsortable && current->Done()) {
                break;
            }

            GraphSpanBase* nextStart = start;
            GraphSpanBase* nextEnd   = end;
            GraphSegment*  next      = current->FindNextXor(&nextStart, &nextEnd, &unsortable);
            if (!next) {
                break;
            }
            if (!current->AddCurveTo(start, end, writer)) {
                return false;
            }
            current = next;
            start   = nextStart;
            end     = nextEnd;
        } while (!writer->IsClosed() && (!unsortable || !start->Starter(end)->Done()));
        if (!writer->IsClosed()) {
            GraphSpan* spanStart = start->Starter(end);
            if (!spanStart->Done()) {
                return false;
            }
        }
        writer->FinishContour();

    } while (true);
    return true;
}

}
