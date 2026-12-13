/**
 * @file winding.cc
 * @brief Initialize signed crossing counts with ordered ray intersections.
 */

/*
 * Copyright 2015 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "../curve/arithmetic.h"
#include "../curve/bounds.h"
#include "../curve/curve.h"
#include "../curve/point.h"
#include "../storage.h"
#include "contour.h"
#include "segment.h"
#include "span.h"

namespace XOS::Picasso::Detail::Boolean {

/*
 * given a prospective edge, compute its initial winding by projecting a ray
 * if the ray hits another edge
 * if the edge doesn't have a winding yet, hop up to that edge and start over
 * concern : check for hops forming a loop
 * if the edge is unsortable, or
 * the intersection is nearly at the ends, or
 * the tangent at the intersection is nearly coincident to the ray,
 * choose a different ray and try again
 * concern : if it is unable to succeed after N tries, try another edge? direction?
 * if no edge is hit, compute the winding directly
 * given the top span, project the most perpendicular ray and look for intersections
 * let's try up and then down. What the hey
 * bestXY is initialized by caller with basePt
 */
using namespace Storage;

/**
 * @brief Selects the half-line used to initialize a winding count.
 */
enum class GraphRayDir {
    /**
     * @brief Left for graph ray dir.
     */
    LEFT,

    /**
     * @brief Top for graph ray dir.
     */
    TOP,

    /**
     * @brief Right for graph ray dir.
     */
    RIGHT,

    /**
     * @brief Bottom for graph ray dir.
     */
    BOTTOM,
};

/**
 * @brief Select the component corresponding to the active axis.
 * @param dir Direction used to probe the arrangement.
 * @return Index of the active coordinate.
 */
static int XyIndex(GraphRayDir dir) {
    return static_cast<int>(dir) & 1;
}

/**
 * @brief Read the position in horizontal-first order.
 * @param pt Candidate position in path coordinates.
 * @param dir Direction used to probe the arrangement.
 * @return Position in horizontal-first order.
 */
static Scalar PtXy(const FloatPoint& pt, GraphRayDir dir) {
    return (&pt.x_)[XyIndex(dir)];
}

/**
 * @brief Read the position in vertical-first order.
 * @param pt Candidate position in path coordinates.
 * @param dir Direction used to probe the arrangement.
 * @return Position in vertical-first order.
 */
static Scalar PtYx(const FloatPoint& pt, GraphRayDir dir) {
    return (&pt.x_)[!XyIndex(dir)];
}

/**
 * @brief Read the tangent components in horizontal-first order.
 * @param v Displacement in path coordinates.
 * @param dir Direction used to probe the arrangement.
 * @return Tangent in horizontal-first order.
 */
static double PtDxdy(const DoubleVector& v, GraphRayDir dir) {
    return (&v.x_)[XyIndex(dir)];
}

/**
 * @brief Read the tangent components in vertical-first order.
 * @param v Displacement in path coordinates.
 * @param dir Direction used to probe the arrangement.
 * @return Tangent in vertical-first order.
 */
static double PtDydx(const DoubleVector& v, GraphRayDir dir) {
    return (&v.x_)[!XyIndex(dir)];
}

/**
 * @brief Identify the side occupied by the current rectangle edge.
 * @param r Bounds of the other region.
 * @param dir Direction used to probe the arrangement.
 * @return Side occupied by the directed edge.
 */
static Scalar RectSide(const FloatRect& r, GraphRayDir dir) {
    return (&r.left_)[static_cast<int>(dir)];
}

/**
 * @brief Test for an overlap transverse to the main sweep direction.
 * @param rect Rectangle in path coordinates.
 * @param pt Candidate position in path coordinates.
 * @param dir Direction used to probe the arrangement.
 * @return True when the transverse projections overlap.
 */
static bool SidewaysOverlap(const FloatRect& rect, const FloatPoint& pt, GraphRayDir dir) {
    int i = !XyIndex(dir);
    return ApproximatelyBetween((&rect.left_)[i], (&pt.x_)[i], (&rect.right_)[i]);
}

/**
 * @brief Compare the candidates in traversal order.
 * @param dir Direction used to probe the arrangement.
 * @return True when the first key precedes the second.
 */
static bool LessThan(GraphRayDir dir) {
    return static_cast<bool>((static_cast<int>(dir) & 2) == 0);
}

/**
 * @brief Orient the tangent for counterclockwise traversal.
 * @param v Displacement in path coordinates.
 * @param dir Direction used to probe the arrangement.
 * @return True when the tangent indicates counterclockwise motion.
 */
static bool CcwDxdy(const DoubleVector& v, GraphRayDir dir) {
    bool vPartPos   = PtDydx(v, dir) > 0;
    bool leftBottom = ((static_cast<int>(dir) + 1) & 2) != 0;
    return vPartPos == leftBottom;
}

/**
 * @brief Links a ray crossing to its source segment and parameter.
 */
struct GraphRayHit {
    /**
     * @brief Choose a ray origin away from known ambiguous crossings.
     * @param span Split interval under consideration.
     * @param t Normalized curve parameter.
     * @return Ray origin and direction for the next winding attempt.
     */
    GraphRayDir MakeTestBase(GraphSpan* span, double t) {
        next_                 = nullptr;
        span_                 = span;
        t_                    = span->T() * (1 - t) + span->Next()->T() * t;
        GraphSegment* segment = span->Segment();
        slope_                = segment->DSlopeAtT(t_);
        pt_                   = segment->PtAtT(t_);
        valid_                = true;
        return fabs(slope_.x_) < fabs(slope_.y_) ? GraphRayDir::LEFT : GraphRayDir::TOP;
    }

    /**
     * @brief Successor in traversal order.
     */
    GraphRayHit* next_;

    /**
     * @brief Current parameter interval on the source segment.
     */
    GraphSpan* span_;

    /**
     * @brief Contact position in path coordinates.
     */
    FloatPoint pt_;

    /**
     * @brief Normalized location along the source curve.
     */
    double t_;

    /**
     * @brief Tangent direction used for ordering.
     */
    DoubleVector slope_;

    /**
     * @brief Whether the stored projection is usable for refinement.
     */
    bool valid_;
};

/**
 * @brief Accumulate eligible crossings of the winding probe.
 * @param base Reference crossing used to classify subsequent hits.
 * @param dir Direction used to probe the arrangement.
 * @param hits Linked list of crossings on the current ray.
 * @param allocator Storage retained until the operation ends.
 */
void GraphContour::RayCheck(
    const GraphRayHit& base,
    GraphRayDir        dir,
    GraphRayHit**      hits,
    Arena*             allocator) {
    /*
     * if the bounds extreme is outside the best, we're done
     */
    Scalar baseXY        = PtXy(base.pt_, dir);
    Scalar boundsXY      = RectSide(bounds_, dir);
    bool   checkLessThan = LessThan(dir);
    if (!ApproximatelyEqual(baseXY, boundsXY) && (baseXY < boundsXY) == checkLessThan) {
        return;
    }
    GraphSegment* testSegment = &head_;
    do {
        testSegment->RayCheck(base, dir, hits, allocator);
    } while ((testSegment = testSegment->Next()));
}

/**
 * @brief Accumulate eligible crossings of the winding probe.
 * @param base Reference crossing used to classify subsequent hits.
 * @param dir Direction used to probe the arrangement.
 * @param hits Linked list of crossings on the current ray.
 * @param allocator Storage retained until the operation ends.
 */
void GraphSegment::RayCheck(
    const GraphRayHit& base,
    GraphRayDir        dir,
    GraphRayHit**      hits,
    Arena*             allocator) {
    if (!SidewaysOverlap(bounds_, base.pt_, dir)) {
        return;
    }
    Scalar baseXY        = PtXy(base.pt_, dir);
    Scalar boundsXY      = RectSide(bounds_, dir);
    bool   checkLessThan = LessThan(dir);
    if (!ApproximatelyEqual(baseXY, boundsXY) && (baseXY < boundsXY) == checkLessThan) {
        return;
    }
    double tVals[3];
    Scalar baseYX = PtYx(base.pt_, dir);
    int    roots  = (*kCurveIntercept[verb_ * 2 + XyIndex(dir)])(pts_, weight_, baseYX, tVals);
    for (int index = 0; index < roots; ++index) {
        double t = tVals[index];
        if (base.span_->Segment() == this && ApproximatelyEqual(base.t_, t)) {
            continue;
        }
        DoubleVector slope;
        FloatPoint   pt;

        bool valid = false;
        if (ApproximatelyZero(t)) {
            pt = pts_[0];
        } else if (ApproximatelyEqual(t, 1)) {
            pt = pts_[GraphVerbToPoints(verb_)];
        } else {
            pt = this->PtAtT(t);
            if (DoublePoint::ApproximatelyEqual(pt, base.pt_)) {
                if (base.span_->Segment() == this) {
                    continue;
                }
            } else {
                Scalar ptXY = PtXy(pt, dir);
                if (!ApproximatelyEqual(baseXY, ptXY) && (baseXY < ptXY) == checkLessThan) {
                    continue;
                }
                slope = this->DSlopeAtT(t);
                if (verb_ == ContourPath::CUBIC_VERB && base.span_->Segment() == this &&
                    RoughlyEqual(base.t_, t) && DoublePoint::RoughlyEqual(pt, base.pt_)) {
                    continue;
                }
                if (fabs(PtDydx(slope, dir) * 10000) > fabs(PtDxdy(slope, dir))) {
                    valid = true;
                }
            }
        }
        GraphSpan* span = this->WindingSpanAtT(t);
        if (!span) {
            valid = false;
        } else if (!span->WindValue() && !span->OppValue()) {
            continue;
        }
        GraphRayHit* newHit = allocator->Make<GraphRayHit>();
        newHit->next_       = *hits;
        newHit->pt_         = pt;
        newHit->slope_      = slope;
        newHit->span_       = span;
        newHit->t_          = t;
        newHit->valid_      = valid;
        *hits               = newHit;
    }
}

/**
 * @brief Locate the interval contributing a ray crossing.
 * @param tHit Parameter of the ray crossing.
 * @return Borrowed graph span within the current operation.
 */
GraphSpan* GraphSegment::WindingSpanAtT(double tHit) {
    GraphSpan*     span = &head_;
    GraphSpanBase* next;
    do {
        next = span->Next();
        if (ApproximatelyEqual(tHit, next->T())) {
            return nullptr;
        }
        if (tHit < next->T()) {
            return span;
        }
    } while (!next->Final() && (span = next->UpCast()));
    return nullptr;
}

/**
 * @brief Compare ray hits by horizontal position.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return True when the first horizontal coordinate sorts earlier.
 */
static bool HitCompareX(const GraphRayHit* a, const GraphRayHit* b) {
    return a->pt_.x_ < b->pt_.x_;
}

/**
 * @brief Compare horizontal ray positions in descending order.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return True when the first horizontal position sorts later.
 */
static bool ReverseHitCompareX(const GraphRayHit* a, const GraphRayHit* b) {
    return b->pt_.x_ < a->pt_.x_;
}

/**
 * @brief Compare ray hits by vertical position.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return True when the first vertical coordinate sorts earlier.
 */
static bool HitCompareY(const GraphRayHit* a, const GraphRayHit* b) {
    return a->pt_.y_ < b->pt_.y_;
}

/**
 * @brief Compare vertical ray positions in descending order.
 * @param a First scalar operand.
 * @param b Second scalar operand.
 * @return True when the first vertical position sorts later.
 */
static bool ReverseHitCompareY(const GraphRayHit* a, const GraphRayHit* b) {
    return b->pt_.y_ < a->pt_.y_;
}

/**
 * @brief Read the tguess.
 * @param tTry Candidate parameter for the current attempt.
 * @param dirOffset Offset selecting the next probe direction.
 * @return Initial parameter estimate for refinement.
 */
static double GetTGuess(int tTry, int* dirOffset) {
    double t   = 0.5;
    *dirOffset = tTry & 1;
    int tBase  = tTry >> 1;
    int tBits  = 0;
    while (tTry >>= 1) {
        t /= 2;
        ++tBits;
    }
    if (tBits) {
        int tIndex = (tBase - 1) & ((1 << tBits) - 1);
        t += t * 2 * tIndex;
    }
    return t;
}

/**
 * @brief Find a start location with a resolvable angular order.
 * @param contourHead First contour in the current arrangement.
 * @return True when a starting winding could be assigned.
 */
bool GraphSpan::SortableTop(GraphContour* contourHead) {
    LocalArena<1024> allocator;
    int              dirOffset;
    double           t = GetTGuess(top_t_try_++, &dirOffset);
    GraphRayHit      hitBase;
    GraphRayDir      dir = hitBase.MakeTestBase(this, t);
    if (hitBase.slope_.x_ == 0 && hitBase.slope_.y_ == 0) {
        return false;
    }
    GraphRayHit* hitHead = &hitBase;
    dir                  = static_cast<GraphRayDir>(static_cast<int>(dir) + dirOffset);
    if (hitBase.span_ && hitBase.span_->Segment()->Verb() > ContourPath::LINE_VERB &&
        !PtDydx(hitBase.slope_, dir)) {
        return false;
    }
    GraphContour* contour = contourHead;
    do {
        if (!contour->Count()) {
            continue;
        }
        contour->RayCheck(hitBase, dir, &hitHead, &allocator);
    } while ((contour = contour->Next()));

    /*
     * sort hits
     */
    STArray<1, GraphRayHit*> sorted;
    GraphRayHit*             hit = hitHead;
    while (hit) {
        sorted.push_back(hit);
        hit = hit->next_;
    }
    int count = sorted.size();
    TQSort(
        sorted.begin(),
        sorted.end(),
        XyIndex(dir)    ? LessThan(dir) ? HitCompareY : ReverseHitCompareY
        : LessThan(dir) ? HitCompareX
                        : ReverseHitCompareX);

    /*
     * verify windings
     */
    const FloatPoint* last    = nullptr;
    int               wind    = 0;
    int               oppWind = 0;
    for (int index = 0; index < count; ++index) {
        hit = sorted[index];
        if (!hit->valid_) {
            return false;
        }
        bool       ccw  = CcwDxdy(hit->slope_, dir);
        GraphSpan* span = hit->span_;
        if (!span) {
            return false;
        }
        GraphSegment* hitSegment = span->Segment();
        if (span->WindValue() == 0 && span->OppValue() == 0) {
            continue;
        }
        if (last && DoublePoint::ApproximatelyEqual(*last, hit->pt_)) {
            return false;
        }
        if (index < count - 1) {
            const FloatPoint& next = sorted[index + 1]->pt_;
            if (DoublePoint::ApproximatelyEqual(next, hit->pt_)) {
                return false;
            }
        }
        bool operand = hitSegment->Operand();
        if (operand) {
            using std::swap;
            swap(wind, oppWind);
        }
        int lastWind  = wind;
        int lastOpp   = oppWind;
        int windValue = ccw ? -span->WindValue() : span->WindValue();
        int oppValue  = ccw ? -span->OppValue() : span->OppValue();
        wind += windValue;
        oppWind += oppValue;
        bool sumSet  = false;
        int  spanSum = span->WindSum();
        int  windSum = GraphSegment::UseInnerWinding(lastWind, wind) ? wind : lastWind;
        if (spanSum == kMinS32) {
            span->SetWindSum(windSum);
            sumSet = true;
        } else {
            /*
             * the need for this condition suggests that UseInnerWinding is flawed
             * happened when last = 1 wind = -1
             */
        }
        int oSpanSum = span->OppSum();
        int oppSum   = GraphSegment::UseInnerWinding(lastOpp, oppWind) ? oppWind : lastOpp;
        if (oSpanSum == kMinS32) {
            span->SetOppSum(oppSum);
        } else {
        }
        if (sumSet) {
            if (this->GlobalState()->Phase() == GraphPhase::FIX_WINDING) {
                hitSegment->Contour()->SetCcw(ccw);
            } else {
                (void)hitSegment->MarkAndChaseWinding(span, span->Next(), windSum, oppSum, nullptr);
                (void)hitSegment->MarkAndChaseWinding(span->Next(), span, windSum, oppSum, nullptr);
            }
        }
        if (operand) {
            using std::swap;
            swap(wind, oppWind);
        }
        last = &hit->pt_;
        this->GlobalState()->BumpNested();
    }
    return true;
}

/**
 * @brief Locate a topmost unfinished span with unambiguous traversal order.
 * @param contourHead First contour in the current arrangement.
 * @return Borrowed graph span within the current operation.
 */
GraphSpan* GraphSegment::FindSortableTop(GraphContour* contourHead) {
    GraphSpan*     span = &head_;
    GraphSpanBase* next;
    do {
        next = span->Next();
        if (span->Done()) {
            continue;
        }
        if (span->WindSum() != kMinS32) {
            return span;
        }
        if (span->SortableTop(contourHead)) {
            return span;
        }
    } while (!next->Final() && (span = next->UpCast()));
    return nullptr;
}

/**
 * @brief Locate a topmost unfinished span with unambiguous traversal order.
 * @param contourHead First contour in the current arrangement.
 * @return Borrowed graph span within the current operation.
 */
GraphSpan* GraphContour::FindSortableTop(GraphContour* contourHead) {
    bool allDone = true;
    if (count_) {
        GraphSegment* testSegment = &head_;
        do {
            if (testSegment->Done()) {
                continue;
            }
            allDone           = false;
            GraphSpan* result = testSegment->FindSortableTop(contourHead);
            if (result) {
                return result;
            }
        } while ((testSegment = testSegment->Next()));
    }
    if (allDone) {
        done_ = true;
    }
    return nullptr;
}

/**
 * @brief Locate a topmost unfinished span with unambiguous traversal order.
 * @param contourHead First contour in the current arrangement.
 * @return Borrowed graph span within the current operation.
 */
GraphSpan* FindSortableTop(GraphContourHead* contourHead) {
    for (int index = 0; index < GraphGlobalState::MAX_WINDING_TRIES; ++index) {
        GraphContour* contour = contourHead;
        do {
            if (contour->Done()) {
                continue;
            }
            GraphSpan* result = contour->FindSortableTop(contourHead);
            if (result) {
                return result;
            }
        } while ((contour = contour->Next()));
    }
    return nullptr;
}

}
