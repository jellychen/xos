/**
 * @file contour.cc
 * @brief Construction and linking of the source edges of each contour.
 */

/*
 * Copyright 2013 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "contour.h"
#include "../storage.h"
#include "path-writer.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Emit the contour in source order.
 * @param path Source contour stream.
 */
void GraphContour::ToPath(ContourPathWriter* path) const {
    if (!this->Count()) {
        return;
    }
    const GraphSegment* segment = &head_;
    do {
        (segment->AddCurveTo(segment->Head(), segment->Tail(), path));
    } while ((segment = segment->Next()));
    path->FinishContour();
    path->Assemble();
}

/**
 * @brief Emit the contour in reverse order.
 * @param path Source contour stream.
 */
void GraphContour::ToReversePath(ContourPathWriter* path) const {
    const GraphSegment* segment = tail_;
    do {
        (segment->AddCurveTo(segment->Tail(), segment->Head(), path));
    } while ((segment = segment->Prev()));
    path->FinishContour();
    path->Assemble();
}

/**
 * @brief Find an interval that has not yet been consumed.
 * @return Borrowed graph span within the current operation.
 */
GraphSpan* GraphContour::UndoneSpan() {
    GraphSegment* testSegment = &head_;
    do {
        if (testSegment->Done()) {
            continue;
        }
        return testSegment->UndoneSpan();
    } while ((testSegment = testSegment->Next()));
    done_ = true;
    return nullptr;
}

/**
 * @brief Register the conic.
 * @param pts Control points in path order.
 * @param weight Middle control weight, ignored for polynomial segments.
 */
void GraphContourBuilder::AddConic(FloatPoint pts[3], Scalar weight) {
    this->Flush();
    contour_->AddConic(pts, weight);
}

/**
 * @brief Register the cubic.
 * @param pts Control points in path order.
 */
void GraphContourBuilder::AddCubic(FloatPoint pts[4]) {
    this->Flush();
    contour_->AddCubic(pts);
}

/**
 * @brief Register the curve.
 * @param verb Command selecting the curve degree and storage layout.
 * @param pts Control points in path order.
 * @param weight Middle control weight, ignored for polynomial segments.
 */
void GraphContourBuilder::AddCurve(ContourPath::Verb verb, const FloatPoint pts[4], Scalar weight) {
    if (ContourPath::LINE_VERB == verb) {
        this->AddLine(pts);
        return;
    }
    Arena* allocator = contour_->GlobalState()->Allocator();
    switch (verb) {
    case ContourPath::QUAD_VERB: {
        FloatPoint* ptStorage = allocator->MakeArrayDefault<FloatPoint>(3);
        memcpy(ptStorage, pts, sizeof(FloatPoint) * 3);
        this->AddQuad(ptStorage);
    } break;
    case ContourPath::CONIC_VERB: {
        FloatPoint* ptStorage = allocator->MakeArrayDefault<FloatPoint>(3);
        memcpy(ptStorage, pts, sizeof(FloatPoint) * 3);
        this->AddConic(ptStorage, weight);
    } break;
    case ContourPath::CUBIC_VERB: {
        FloatPoint* ptStorage = allocator->MakeArrayDefault<FloatPoint>(4);
        memcpy(ptStorage, pts, sizeof(FloatPoint) * 4);
        this->AddCubic(ptStorage);
    } break;
    default: break;
    }
}

/**
 * @brief Register the line.
 * @param pts Control points in path order.
 */
void GraphContourBuilder::AddLine(const FloatPoint pts[2]) {
    /*
     * if the previous line added is the exact opposite, eliminate both
     */
    if (last_is_line_) {
        if (last_line_[0] == pts[1] && last_line_[1] == pts[0]) {
            last_is_line_ = false;
            return;
        } else {
            Flush();
        }
    }
    memcpy(last_line_, pts, sizeof(last_line_));
    last_is_line_ = true;
}

/**
 * @brief Register the quadratic.
 * @param pts Control points in path order.
 */
void GraphContourBuilder::AddQuad(FloatPoint pts[3]) {
    this->Flush();
    contour_->AddQuad(pts);
}

/**
 * @brief Commit pending edges before beginning another contour.
 */
void GraphContourBuilder::Flush() {
    if (!last_is_line_) {
        return;
    }
    Arena*      allocator = contour_->GlobalState()->Allocator();
    FloatPoint* ptStorage = allocator->MakeArrayDefault<FloatPoint>(2);
    memcpy(ptStorage, last_line_, sizeof(last_line_));
    (void)contour_->AddLine(ptStorage);
    last_is_line_ = false;
}

}
