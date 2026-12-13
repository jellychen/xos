/**
 * @file contour-head.h
 * @brief Head of the sorted contour chain.
 */

/*
 * Copyright 2013 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_CONTOUR_HEAD_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_CONTOUR_HEAD_H

#include "contour-base.h"

namespace XOS::Picasso::Detail::Boolean {

class GraphAngle;
class GraphCoincidence;
class ContourPathWriter;
enum class GraphRayDir;
struct GraphRayHit;

/**
 * @brief Anchors the sorted contour chain for one operation.
 */
class GraphContourHead : public GraphContour {
public:

    /**
     * @brief Link a fresh contour after the current tail.
     * @return Borrowed graph contour within the current operation.
     */
    GraphContour* AppendContour() {
        GraphContour* contour = this->GlobalState()->Allocator()->Make<GraphContourHead>();
        contour->SetNext(nullptr);
        GraphContour* prev = this;
        GraphContour* next;
        while ((next = prev->Next())) {
            prev = next;
        }
        prev->SetNext(contour);
        return contour;
    }

    /**
     * @brief Connect consecutive source edges throughout the contour chain.
     */
    void JoinAllSegments() {
        GraphContour* next = this;
        do {
            if (!next->Count()) {
                continue;
            }
            next->JoinSegments();
        } while ((next = next->Next()));
    }

    /**
     * @brief Unlink the selected entry while retaining the remaining order.
     * @param contour Contour owning the source edge.
     */
    void Remove(GraphContour* contour) {
        if (contour == this) {
            return;
        }

        GraphContour* prev = this;
        GraphContour* next;
        while ((next = prev->Next()) != contour) {
            prev = next;
        }

        prev->SetNext(nullptr);
    }
};

}

#endif
