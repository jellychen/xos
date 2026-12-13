/**
 * @file contour.h
 * @brief Construction and linking of the source edges of each contour.
 */

/*
 * Copyright 2013 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_CONTOUR_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_GRAPH_CONTOUR_H

#include "../curve/arithmetic.h"
#include "../curve/bounds.h"
#include "../storage.h"
#include "contour-base.h"
#include "contour-head.h"
#include "segment.h"
#include "span.h"

namespace XOS::Picasso::Detail::Boolean {

class GraphAngle;
class GraphCoincidence;
class ContourPathWriter;
enum class GraphRayDir;
struct GraphRayHit;

/**
 * @brief Copies normalized edges into operation storage in contour order.
 */
class GraphContourBuilder {
public:

    /**
     * @brief Bind the edge builder to the current contour.
     * @param contour Contour owning the source edge.
     */
    GraphContourBuilder(GraphContour* contour) : contour_(contour), last_is_line_(false) {
    }

    /**
     * @brief Register the conic.
     * @param pts Control points in path order.
     * @param weight Middle control weight, ignored for polynomial segments.
     */
    void AddConic(FloatPoint pts[3], Scalar weight);

    /**
     * @brief Register the cubic.
     * @param pts Control points in path order.
     */
    void AddCubic(FloatPoint pts[4]);

    /**
     * @brief Register the curve.
     * @param verb Command selecting the curve degree and storage layout.
     * @param pts Control points in path order.
     * @param weight Middle control weight, ignored for polynomial segments.
     */
    void AddCurve(ContourPath::Verb verb, const FloatPoint pts[4], Scalar weight = 1);

    /**
     * @brief Register the line.
     * @param pts Control points in path order.
     */
    void AddLine(const FloatPoint pts[2]);

    /**
     * @brief Register the quadratic.
     * @param pts Control points in path order.
     */
    void AddQuad(FloatPoint pts[3]);

    /**
     * @brief Commit pending edges before beginning another contour.
     */
    void Flush();

    /**
     * @brief Read the owning contour.
     * @return Borrowed owning contour within this operation.
     */
    GraphContour* Contour() {
        return contour_;
    }

    /**
     * @brief Record the owning contour.
     * @param contour Contour owning the source edge.
     */
    void SetContour(GraphContour* contour) {
        Flush();
        contour_ = contour;
    }

protected:

    /**
     * @brief Parent chain of source edges.
     */
    GraphContour* contour_;

    /**
     * @brief Previously emitted line eligible for extension.
     */
    FloatPoint last_line_[2];

    /**
     * @brief Whether the preceding edge was straight.
     */
    bool last_is_line_;
};

}

#endif
