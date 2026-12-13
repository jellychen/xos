/**
 * @file path-writer.cc
 * @brief Emit closed curved contours and reconnect ambiguous endpoints.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "path-writer.h"
#include "../curve/arithmetic.h"
#include "../storage.h"
#include "segment.h"
#include "span.h"

namespace XOS::Picasso::Detail::Boolean {

using namespace Storage;

/**
 * @brief Begin collecting contours under the requested fill convention.
 * @param ft Interior convention for the completed contour stream.
 */
ContourPathWriter::ContourPathWriter(ContourPathFillType ft) : builder_(ft) {
    Init();
}

/**
 * @brief Close the current contour at its starting point.
 */
void ContourPathWriter::Close() {
    if (current_.IsEmpty()) {
        return;
    }

    current_.Close();
    /*
     * The first closed contour can transfer its arrays directly. Subsequent
     * contours append into the same stream while retaining the output fill rule.
     */
    if (builder_.IsEmpty()) {
        builder_.verbs_.swap(current_.verbs_);
        builder_.pts_.swap(current_.pts_);
    } else {
        builder_.AddRaw(current_);
    }
    Init();
}

/**
 * @brief Process a rational quadratic in the output stream.
 * @param pt1 First control of the candidate edge.
 * @param pt2 Second control of the candidate edge.
 * @param weight Middle control weight, ignored for polynomial segments.
 */
void ContourPathWriter::ConicTo(
    [[maybe_unused]] const FloatPoint& pt1,
    const GraphPtT*                    pt2,
    [[maybe_unused]] Scalar            weight) {
    /*
     * An unexpected rational curve invalidates the operation. Never return a partial path.
     */
    unsupported_ = true;
    this->Update(pt2);
}

/**
 * @brief Append a cubic retaining both interior controls.
 * @param pt1 First interior control.
 * @param pt2 Second interior control.
 * @param pt3 Final endpoint.
 */
void ContourPathWriter::CubicTo(const FloatPoint& pt1, const FloatPoint& pt2, const GraphPtT* pt3) {
    FloatPoint pt3pt = this->Update(pt3);
    current_.CubicTo(pt1, pt2, pt3pt);
}

/**
 * @brief Coalesce consecutive collinear output edges before emission.
 * @param pt Candidate position in path coordinates.
 * @return True when the new endpoint could be retained.
 */
bool ContourPathWriter::DeferredLine(const GraphPtT* pt) {
    if (defer_[0] == pt) {
        return true;
    }
    if (pt->Contains(defer_[0])) {
        return true;
    }
    if (this->MatchedLast(pt)) {
        return false;
    }
    if (defer_[1] && this->ChangedSlopes(pt)) {
        this->LineTo();
        defer_[0] = defer_[1];
    }
    defer_[1] = pt;
    return true;
}

/**
 * @brief Delay starting a contour until it contains a drawable edge.
 * @param pt Candidate position in path coordinates.
 */
void ContourPathWriter::DeferredMove(const GraphPtT* pt) {
    if (!defer_[1]) {
        first_pt_t_ = defer_[0] = pt;
        return;
    }

    if (!this->MatchedLast(pt)) {
        this->FinishContour();
        first_pt_t_ = defer_[0] = pt;
    }
}

/**
 * @brief Commit a closed contour or retain the fragment for later assembly.
 */
void ContourPathWriter::FinishContour() {
    if (!this->MatchedLast(defer_[0])) {
        if (!defer_[1]) {
            return;
        }
        this->LineTo();
    }
    if (current_.IsEmpty()) {
        return;
    }
    if (this->IsClosed()) {
        this->Close();
    } else {
        end_pt_ts_.push_back(first_pt_t_);
        end_pt_ts_.push_back(defer_[1]);
        partials_.push_back(std::move(current_));
        this->Init();
    }
}

/**
 * @brief Initialize the state required before the first traversal.
 */
void ContourPathWriter::Init() {
    current_.Reset();
    first_pt_t_ = defer_[0] = defer_[1] = nullptr;
}

/**
 * @brief Test whether the geometry is closed.
 * @return True when the geometry is closed.
 */
bool ContourPathWriter::IsClosed() const {
    return this->MatchedLast(first_pt_t_);
}

/**
 * @brief Extend the current contour with a straight edge.
 */
void ContourPathWriter::LineTo() {
    if (current_.IsEmpty()) {
        this->MoveTo();
    }
    current_.LineTo(defer_[1]->pt_);
}

/**
 * @brief Check whether a new point repeats the last emitted endpoint.
 * @param test Candidate to compare with the current geometry.
 * @return True when the point duplicates the last endpoint.
 */
bool ContourPathWriter::MatchedLast(const GraphPtT* test) const {
    if (test == defer_[1]) {
        return true;
    }
    if (!test) {
        return false;
    }
    if (!defer_[1]) {
        return false;
    }
    return test->Contains(defer_[1]);
}

/**
 * @brief Establish the starting point of the next contour.
 */
void ContourPathWriter::MoveTo() {
    current_.MoveTo(first_pt_t_->pt_);
}

/**
 * @brief Append a quadratic retaining its interior control.
 * @param pt1 First interior control.
 * @param pt2 Final endpoint.
 */
void ContourPathWriter::QuadTo(const FloatPoint& pt1, const GraphPtT* pt2) {
    FloatPoint pt2pt = this->Update(pt2);
    current_.QuadTo(pt1, pt2pt);
}

/*
 * if last point to be written matches the current path's first point, alter the
 * last to avoid writing a degenerate lineTo when the path is closed
 */

/**
 * @brief Reconcile the current endpoint with the pending contour.
 * @param pt Candidate position in path coordinates.
 * @return Position in path coordinates.
 */
FloatPoint ContourPathWriter::Update(const GraphPtT* pt) {
    if (!defer_[1]) {
        this->MoveTo();
    } else if (!this->MatchedLast(defer_[0])) {
        this->LineTo();
    }
    FloatPoint result = pt->pt_;
    if (first_pt_t_ && result != first_pt_t_->pt_ && first_pt_t_->Contains(pt)) {
        result = first_pt_t_->pt_;
    }

    /*
     * set both to know that there is not a pending deferred line
     */
    defer_[0] = defer_[1] = pt;
    return result;
}

/**
 * @brief Determine whether open output fragments remain.
 * @return True when the writer still holds open fragments.
 */
bool ContourPathWriter::SomeAssemblyRequired() {
    this->FinishContour();
    return !end_pt_ts_.empty();
}

/**
 * @brief Test whether the deferred line must end at the previous vertex.
 * @param ptT Position paired with its source parameter.
 * @return True when the new direction requires emitting a corner.
 */
bool ContourPathWriter::ChangedSlopes(const GraphPtT* ptT) const {
    if (MatchedLast(defer_[0])) {
        return false;
    }
    FloatVector deferDxdy = defer_[1]->pt_ - defer_[0]->pt_;
    FloatVector lineDxdy  = ptT->pt_ - defer_[1]->pt_;
    return deferDxdy.x_ * lineDxdy.y_ != deferDxdy.y_ * lineDxdy.x_;
}

/**
 * @brief Orders fragment endpoint indices by their stored connection costs.
 */
class DistanceLessThan {
public:

    /**
     * @brief Borrow the endpoint cost array for the duration of the sort.
     * @param distances Borrowed array of endpoint distances.
     */
    DistanceLessThan(double* distances) : distances_(distances) {
    }

    /**
     * @brief Borrowed endpoint separation table used by the sort comparator.
     */
    double* distances_;

    /**
     * @brief Order endpoint pairs by their recorded distances.
     * @param one Index of the first candidate pair.
     * @param two Index of the second candidate pair.
     * @return True when the first candidate has lower cost.
     */
    bool operator()(const int one, const int two) const {
        return distances_[one] < distances_[two];
    }
};

/*
 *     check start and end of each contour
 *     if not the same, record them
 *     match them up
 *     connect closest
 *     reassemble contour pieces into new path
 */

/**
 * @brief Pair open fragment endpoints and append the resulting closed contours.
 * @throws std::bad_alloc If scratch or command storage cannot grow.
 */
void ContourPathWriter::Assemble() {
    if (!this->SomeAssemblyRequired()) {
        return;
    }

    /*
     * starts, ends of partial contours
     */
    auto* runs = end_pt_ts_.begin();

    /*
     * all starts and ends
     */
    int endCount = end_pt_ts_.size();

    /*
     * Limit the number of partial contours to avoid O(N^2) complexity and integer overflows.
     * 10,000 partial contours results in 20,000 ends and ~200,000,000 distance entries.
     */
    constexpr int kMaxPartialContours = 10000;
    if (endCount > kMaxPartialContours * 2) {
        unsupported_ = true;
        return;
    }

    /*
     * lengthen any partial contour adjacent to a simple segment
     */
    for (int pIndex = 0; pIndex < endCount; pIndex++) {
        GraphPtT*         opPtT = const_cast<GraphPtT*>(runs[pIndex]);
        ContourPathWriter partWriter(ContourPathFillType::DEFAULT);
        do {
            if (!ZeroOrOne(opPtT->t_)) {
                break;
            }
            GraphSpanBase* opSpanBase = opPtT->Span();
            GraphSpanBase* start = opPtT->t_ ? opSpanBase->Prev() : opSpanBase->UpCast()->Next();
            int            step  = opPtT->t_ ? 1 : -1;
            const GraphSegment* opSegment   = opSpanBase->Segment();
            const GraphSegment* nextSegment = opSegment->IsSimple(&start, &step);
            if (!nextSegment) {
                break;
            }
            GraphSpanBase* opSpanEnd = start->T() ? start->Prev() : start->UpCast()->Next();
            if (start->Starter(opSpanEnd)->AlreadyAdded()) {
                break;
            }
            nextSegment->AddCurveTo(start, opSpanEnd, &partWriter);
            opPtT        = opSpanEnd->PtT();
            runs[pIndex] = opPtT;
        } while (true);
        partWriter.FinishContour();
        const TArray<ContourPathBuilder>& partPartials = partWriter.Partials();
        if (partPartials.empty()) {
            continue;
        }

        /*
         * if pIndex is even, reverse and prepend to partials_; otherwise, append
         */
        ContourPathBuilder& partial = partials_[pIndex >> 1];
        const ContourPath&  part    = partPartials.front();
        if (pIndex & 1) {
            partial.AddPath(part, ContourPath::EXTEND_ADD_PATH_MODE);
        } else {
            ContourPathBuilder reverse;
            ContourPathPriv::ReverseAddPath(&reverse, part);
            reverse.AddPath(partial.Detach(), ContourPath::EXTEND_ADD_PATH_MODE);
            partial = std::move(reverse);
        }
    }
    Buffer<int> sLink, eLink;
    int         linkCount = endCount / 2;
    sLink.Append(linkCount);
    eLink.Append(linkCount);
    int rIndex, iIndex;
    for (rIndex = 0; rIndex < linkCount; ++rIndex) {
        sLink[rIndex] = eLink[rIndex] = kMaxS32;
    }
    const int                entries = endCount * (endCount - 1) / 2;
    STArray<8, double, true> distances(entries);
    STArray<8, int, true>    sortedDist(entries);
    STArray<8, int, true>    distLookup(entries);
    int                      rRow   = 0;
    int                      dIndex = 0;
    for (rIndex = 0; rIndex < endCount - 1; ++rIndex) {
        const GraphPtT* oPtT = runs[rIndex];
        for (iIndex = rIndex + 1; iIndex < endCount; ++iIndex) {
            const GraphPtT* iPtT = runs[iIndex];
            double          dx   = iPtT->pt_.x_ - oPtT->pt_.x_;
            double          dy   = iPtT->pt_.y_ - oPtT->pt_.y_;
            double          dist = dx * dx + dy * dy;
            distLookup.push_back(rRow + iIndex);

            /*
             * oStart distance from iStart
             */
            distances.push_back(dist);
            sortedDist.push_back(dIndex++);
        }
        rRow += endCount;
    }

    TQSort<int>(sortedDist.begin(), sortedDist.end(), DistanceLessThan(distances.begin()));

    /*
     * number of start/end pairs
     */
    int remaining = linkCount;
    for (rIndex = 0; rIndex < entries; ++rIndex) {
        int pair     = sortedDist[rIndex];
        pair         = distLookup[pair];
        int  row     = pair / endCount;
        int  col     = pair - row * endCount;
        int  ndxOne  = row >> 1;
        bool endOne  = row & 1;
        int* linkOne = endOne ? eLink.begin() : sLink.begin();
        if (linkOne[ndxOne] != kMaxS32) {
            continue;
        }
        int  ndxTwo  = col >> 1;
        bool endTwo  = col & 1;
        int* linkTwo = endTwo ? eLink.begin() : sLink.begin();
        if (linkTwo[ndxTwo] != kMaxS32) {
            continue;
        }

        bool flip       = endOne == endTwo;
        linkOne[ndxOne] = flip ? ~ndxTwo : ndxTwo;
        linkTwo[ndxTwo] = flip ? ~ndxOne : ndxOne;
        if (!--remaining) {
            break;
        }
    }

    rIndex = 0;
    do {
        bool forward = true;
        bool first   = true;
        int  sIndex  = sLink[rIndex];

        sLink[rIndex] = kMaxS32;
        int eIndex;
        if (sIndex < 0) {
            eIndex         = sLink[~sIndex];
            sLink[~sIndex] = kMaxS32;
        } else {
            eIndex        = eLink[sIndex];
            eLink[sIndex] = kMaxS32;
        }

        do {
            /*
             * Assembly writes only to the destination. Borrow each fragment
             * until its controls have been appended in the required direction.
             */
            const ContourPath& contour = partials_[rIndex];
            if (!first && (builder_.pts_.empty() || (!forward && contour.pts_.empty()))) {
                return;
            }
            if (forward) {
                builder_.AddPath(
                    contour,
                    first ? ContourPath::APPEND_ADD_PATH_MODE : ContourPath::EXTEND_ADD_PATH_MODE);
            } else {
                ContourPathPriv::ReversePathTo(&builder_, contour);
            }
            if (first) {
                first = false;
            }
            if (sIndex == ((rIndex != eIndex) ^ forward ? eIndex : ~eIndex)) {
                builder_.Close();
                break;
            }
            if (forward) {
                eIndex = eLink[rIndex];

                eLink[rIndex] = kMaxS32;
                if (eIndex >= 0) {
                    sLink[eIndex] = kMaxS32;
                } else {
                    eLink[~eIndex] = kMaxS32;
                }
            } else {
                eIndex = sLink[rIndex];

                sLink[rIndex] = kMaxS32;
                if (eIndex >= 0) {
                    eLink[eIndex] = kMaxS32;
                } else {
                    sLink[~eIndex] = kMaxS32;
                }
            }
            rIndex = eIndex;
            if (rIndex < 0) {
                forward ^= 1;
                rIndex = ~rIndex;
            }
        } while (true);
        for (rIndex = 0; rIndex < linkCount; ++rIndex) {
            if (sLink[rIndex] != kMaxS32) {
                break;
            }
        }
    } while (rIndex < linkCount);
}

}
