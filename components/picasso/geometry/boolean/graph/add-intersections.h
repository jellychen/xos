/**
 * @file add-intersections.h
 * @brief Broad-phase contour rejection and insertion of paired split parameters.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_ADD_INTERSECTIONS_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_ADD_INTERSECTIONS_H

#include "../storage.h"

namespace XOS::Picasso::Detail::Boolean {

class GraphCoincidence;
class GraphContour;

/**
 * @brief Split both contour chains at their common curve parameters.
 * @param test Candidate to compare with the current geometry.
 * @param next Successor in traversal order.
 * @param coincidence Shared registry of overlapping segments.
 * @return True when later contours may still intersect the current contour.
 */
bool AddIntersectTs(GraphContour* test, GraphContour* next, GraphCoincidence* coincidence);

}

#endif
