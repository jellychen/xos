/**
 * @file add-intersections.cc
 * @brief Broad-phase contour rejection and insertion of paired split parameters.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "add-intersections.h"
#include "../curve/arithmetic.h"
#include "../curve/bounds.h"
#include "../curve/conic.h"
#include "../curve/cubic.h"
#include "../curve/point.h"
#include "../curve/quad.h"
#include "../intersection/intersection-helper.h"
#include "../intersection/intersections.h"
#include "../storage.h"
#include "coincidence.h"
#include "contour.h"
#include "segment.h"
#include "span.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Split both contour chains at their common curve parameters.
 * @param test Candidate to compare with the current geometry.
 * @param next Successor in traversal order.
 * @param coincidence Shared registry of overlapping segments.
 * @return True when later contours may still intersect the current contour.
 */
bool AddIntersectTs(GraphContour* test, GraphContour* next, GraphCoincidence* coincidence) {
    if (test != next) {
        if (AlmostLessUlps(test->Bounds().bottom_, next->Bounds().top_)) {
            return false;
        }

        /*
         * OPTIMIZATION: outset contour bounds a smidgen instead?
         */
        if (!GraphBounds::Intersects(test->Bounds(), next->Bounds())) {
            return true;
        }
    }
    IntersectionHelper wt;
    wt.Init(test);
    do {
        IntersectionHelper wn;
        wn.Init(next);
        if (test == next && !wn.StartAfter(wt)) {
            continue;
        }
        do {
            if (!GraphBounds::Intersects(wt.Bounds(), wn.Bounds())) {
                continue;
            }
            int           pts = 0;
            Intersections ts{};
            bool          swap = false;
            DQuad         quad1, quad2;
            DConic        conic1, conic2;
            DCubic        cubic1, cubic2;
            switch (wt.GetSegmentType()) {
            case IntersectionHelper::HORIZONTAL_LINE_SEGMENT:
                swap = true;
                switch (wn.GetSegmentType()) {
                case IntersectionHelper::HORIZONTAL_LINE_SEGMENT:
                case IntersectionHelper::VERTICAL_LINE_SEGMENT:
                case IntersectionHelper::LINE_SEGMENT:
                    pts = ts.LineHorizontal(wn.Pts(), wt.Left(), wt.Right(), wt.Y(), wt.XFlipped());
                    break;
                case IntersectionHelper::QUAD_SEGMENT:
                    pts = ts.QuadHorizontal(wn.Pts(), wt.Left(), wt.Right(), wt.Y(), wt.XFlipped());
                    break;
                case IntersectionHelper::CONIC_SEGMENT:
                    pts = ts.ConicHorizontal(
                        wn.Pts(), wn.Weight(), wt.Left(), wt.Right(), wt.Y(), wt.XFlipped());
                    break;
                case IntersectionHelper::CUBIC_SEGMENT:
                    pts =
                        ts.CubicHorizontal(wn.Pts(), wt.Left(), wt.Right(), wt.Y(), wt.XFlipped());
                    break;
                default: break;
                }
                break;
            case IntersectionHelper::VERTICAL_LINE_SEGMENT:
                swap = true;
                switch (wn.GetSegmentType()) {
                case IntersectionHelper::HORIZONTAL_LINE_SEGMENT:
                case IntersectionHelper::VERTICAL_LINE_SEGMENT:
                case IntersectionHelper::LINE_SEGMENT:            {
                    pts = ts.LineVertical(wn.Pts(), wt.Top(), wt.Bottom(), wt.X(), wt.YFlipped());
                    break;
                }
                case IntersectionHelper::QUAD_SEGMENT: {
                    pts = ts.QuadVertical(wn.Pts(), wt.Top(), wt.Bottom(), wt.X(), wt.YFlipped());
                    break;
                }
                case IntersectionHelper::CONIC_SEGMENT: {
                    pts = ts.ConicVertical(
                        wn.Pts(), wn.Weight(), wt.Top(), wt.Bottom(), wt.X(), wt.YFlipped());
                    break;
                }
                case IntersectionHelper::CUBIC_SEGMENT: {
                    pts = ts.CubicVertical(wn.Pts(), wt.Top(), wt.Bottom(), wt.X(), wt.YFlipped());
                    break;
                }
                default: break;
                }
                break;
            case IntersectionHelper::LINE_SEGMENT:
                switch (wn.GetSegmentType()) {
                case IntersectionHelper::HORIZONTAL_LINE_SEGMENT:
                    pts = ts.LineHorizontal(wt.Pts(), wn.Left(), wn.Right(), wn.Y(), wn.XFlipped());
                    break;
                case IntersectionHelper::VERTICAL_LINE_SEGMENT:
                    pts = ts.LineVertical(wt.Pts(), wn.Top(), wn.Bottom(), wn.X(), wn.YFlipped());
                    break;
                case IntersectionHelper::LINE_SEGMENT: pts = ts.LineLine(wt.Pts(), wn.Pts()); break;
                case IntersectionHelper::QUAD_SEGMENT:
                    swap = true;
                    pts  = ts.QuadLine(wn.Pts(), wt.Pts());
                    break;
                case IntersectionHelper::CONIC_SEGMENT:
                    swap = true;
                    pts  = ts.ConicLine(wn.Pts(), wn.Weight(), wt.Pts());
                    break;
                case IntersectionHelper::CUBIC_SEGMENT:
                    swap = true;
                    pts  = ts.CubicLine(wn.Pts(), wt.Pts());
                    break;
                default: break;
                }
                break;
            case IntersectionHelper::QUAD_SEGMENT:
                switch (wn.GetSegmentType()) {
                case IntersectionHelper::HORIZONTAL_LINE_SEGMENT:
                    pts = ts.QuadHorizontal(wt.Pts(), wn.Left(), wn.Right(), wn.Y(), wn.XFlipped());
                    break;
                case IntersectionHelper::VERTICAL_LINE_SEGMENT:
                    pts = ts.QuadVertical(wt.Pts(), wn.Top(), wn.Bottom(), wn.X(), wn.YFlipped());
                    break;
                case IntersectionHelper::LINE_SEGMENT: pts = ts.QuadLine(wt.Pts(), wn.Pts()); break;
                case IntersectionHelper::QUAD_SEGMENT: {
                    pts = ts.Intersect(quad1.Set(wt.Pts()), quad2.Set(wn.Pts()));
                    break;
                }
                case IntersectionHelper::CONIC_SEGMENT: {
                    swap = true;
                    pts  = ts.Intersect(conic2.Set(wn.Pts(), wn.Weight()), quad1.Set(wt.Pts()));
                    break;
                }
                case IntersectionHelper::CUBIC_SEGMENT: {
                    swap = true;
                    pts  = ts.Intersect(cubic2.Set(wn.Pts()), quad1.Set(wt.Pts()));
                    break;
                }
                default: break;
                }
                break;
            case IntersectionHelper::CONIC_SEGMENT:
                switch (wn.GetSegmentType()) {
                case IntersectionHelper::HORIZONTAL_LINE_SEGMENT:
                    pts = ts.ConicHorizontal(
                        wt.Pts(), wt.Weight(), wn.Left(), wn.Right(), wn.Y(), wn.XFlipped());
                    break;
                case IntersectionHelper::VERTICAL_LINE_SEGMENT:
                    pts = ts.ConicVertical(
                        wt.Pts(), wt.Weight(), wn.Top(), wn.Bottom(), wn.X(), wn.YFlipped());
                    break;
                case IntersectionHelper::LINE_SEGMENT:
                    pts = ts.ConicLine(wt.Pts(), wt.Weight(), wn.Pts());
                    break;
                case IntersectionHelper::QUAD_SEGMENT: {
                    pts = ts.Intersect(conic1.Set(wt.Pts(), wt.Weight()), quad2.Set(wn.Pts()));
                    break;
                }
                case IntersectionHelper::CONIC_SEGMENT: {
                    pts = ts.Intersect(
                        conic1.Set(wt.Pts(), wt.Weight()), conic2.Set(wn.Pts(), wn.Weight()));
                    break;
                }
                case IntersectionHelper::CUBIC_SEGMENT: {
                    swap = true;
                    pts  = ts.Intersect(cubic2.Set(wn.Pts()), conic1.Set(wt.Pts(), wt.Weight()));
                    break;
                }
                }
                break;
            case IntersectionHelper::CUBIC_SEGMENT:
                switch (wn.GetSegmentType()) {
                case IntersectionHelper::HORIZONTAL_LINE_SEGMENT:
                    pts =
                        ts.CubicHorizontal(wt.Pts(), wn.Left(), wn.Right(), wn.Y(), wn.XFlipped());
                    break;
                case IntersectionHelper::VERTICAL_LINE_SEGMENT:
                    pts = ts.CubicVertical(wt.Pts(), wn.Top(), wn.Bottom(), wn.X(), wn.YFlipped());
                    break;
                case IntersectionHelper::LINE_SEGMENT:
                    pts = ts.CubicLine(wt.Pts(), wn.Pts());
                    break;
                case IntersectionHelper::QUAD_SEGMENT: {
                    pts = ts.Intersect(cubic1.Set(wt.Pts()), quad2.Set(wn.Pts()));
                    break;
                }
                case IntersectionHelper::CONIC_SEGMENT: {
                    pts = ts.Intersect(cubic1.Set(wt.Pts()), conic2.Set(wn.Pts(), wn.Weight()));
                    break;
                }
                case IntersectionHelper::CUBIC_SEGMENT: {
                    pts = ts.Intersect(cubic1.Set(wt.Pts()), cubic2.Set(wn.Pts()));
                    break;
                }
                default: break;
                }
                break;
            default: break;
            }
            int       coinIndex = -1;
            GraphPtT* coinPtT[2];
            for (int pt = 0; pt < pts; ++pt) {
                /*
                 * if t value is used to compute pt in addT, error may creep in and
                 * rect intersections may result in non-rects. if pt value from intersection
                 * is passed in, current tests break. As a workaround, pass in pt
                 * value from intersection only if pt.x and pt.y is integral
                 */
                FloatPoint iPt           = ts.Pt(pt).AsFloatPoint();
                bool       iPtIsIntegral = iPt.x_ == floor(iPt.x_) && iPt.y_ == floor(iPt.y_);
                GraphPtT*  testTAt       = iPtIsIntegral ? wt.Segment()->AddT(ts[swap][pt], iPt)
                                                         : wt.Segment()->AddT(ts[swap][pt]);
                GraphPtT*  nextTAt       = iPtIsIntegral ? wn.Segment()->AddT(ts[!swap][pt], iPt)
                                                         : wn.Segment()->AddT(ts[!swap][pt]);
                if (!testTAt->Contains(nextTAt)) {
                    /*
                     * Returns nullptr if pair
                     */
                    GraphPtT* oppPrev = testTAt->OppPrev(nextTAt);

                    /*
                     * already share a pt-t loop.
                     */
                    if (oppPrev) {
                        testTAt->Span()->MergeMatches(nextTAt->Span());
                        testTAt->AddOpp(nextTAt, oppPrev);
                    }
                    if (testTAt->pt_ != nextTAt->pt_) {
                        testTAt->Span()->Unaligned();
                        nextTAt->Span()->Unaligned();
                    }
                }
                if (!ts.IsCoincident(pt)) {
                    continue;
                }
                if (coinIndex < 0) {
                    coinPtT[0] = testTAt;
                    coinPtT[1] = nextTAt;
                    coinIndex  = pt;
                    continue;
                }
                if (coinPtT[0]->Span() == testTAt->Span()) {
                    coinIndex = -1;
                    continue;
                }
                if (coinPtT[1]->Span() == nextTAt->Span()) {
                    /*
                     * coincidence span collapsed
                     */
                    coinIndex = -1;
                    continue;
                }
                if (swap) {
                    using std::swap;
                    swap(coinPtT[0], coinPtT[1]);
                    swap(testTAt, nextTAt);
                }

                if (coinPtT[0]->Span()->Deleted()) {
                    coinIndex = -1;
                    continue;
                }
                if (testTAt->Span()->Deleted()) {
                    coinIndex = -1;
                    continue;
                }
                coincidence->Add(coinPtT[0], testTAt, coinPtT[1], nextTAt);
                coinIndex = -1;
            }

        } while (wn.Advance());
    } while (wt.Advance());
    return true;
}

}
