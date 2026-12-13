/**
 * @file junction.h
 * @brief Resolve winding and outstanding branches at contour junctions.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_JUNCTION_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_JUNCTION_H

#include "../curve/arithmetic.h"
#include "../storage.h"

namespace XOS::Picasso::Detail::Boolean {

class GraphAngle;
class GraphCoincidence;
class GraphContourHead;
class GraphSegment;
class GraphSpan;
class GraphSpanBase;
class ContourPath;
struct FloatRect;
template <typename T>
class Buffer;

/**
 * @brief Recover the incoming signed crossing count at a junction.
 * @param start Start of the directed interval.
 * @param end End of the directed interval.
 * @param windingPtr Receives the signed count at the incident direction.
 * @param sortablePtr Receives whether the junction has a consistent order.
 * @return Borrowed graph angle within the current operation.
 */
const GraphAngle*
AngleWinding(GraphSpanBase* start, GraphSpanBase* end, int* windingPtr, bool* sortablePtr);

/**
 * @brief Resume a pending branch in the unary boundary walk.
 * @param chase Unfinished junctions to revisit after this branch.
 * @param startPtr Start location updated as traversal advances.
 * @param endPtr End location updated as traversal advances.
 * @return Borrowed graph segment within the current operation.
 */
GraphSegment*
FindChase(Buffer<GraphSpanBase*>* chase, GraphSpanBase** startPtr, GraphSpanBase** endPtr);

/**
 * @brief Locate a topmost unfinished span with unambiguous traversal order.
 * @param contourHead First contour in the current arrangement.
 * @return Borrowed graph span within the current operation.
 */
GraphSpan* FindSortableTop(GraphContourHead* contourHead);

/**
 * @brief Locate an unfinished interval when geometric ordering is ambiguous.
 * @param contourHead First contour in the current arrangement.
 * @return Borrowed graph span within the current operation.
 */
GraphSpan* FindUndone(GraphContourHead* contourHead);

/**
 * @brief Order live contours by their upper bounds for the intersection sweep.
 * @param contourList Sorted chain of contours for this operation.
 * @param evenOdd Whether the first input uses crossing parity.
 * @param oppEvenOdd Whether the second input uses crossing parity.
 * @return True when at least one live contour remains.
 */
bool SortContourList(GraphContourHead** contourList, bool evenOdd, bool oppEvenOdd);

/**
 * @brief Align shared endpoints before transferring winding across overlaps.
 * @param contourList Sorted chain of contours for this operation.
 * @param coincidence Shared registry of overlapping segments.
 * @return False if the selected boundary cannot be reconstructed.
 */
bool HandleCoincidence(GraphContourHead* contourList, GraphCoincidence* coincidence);

}

#endif
