/**
 * @file intersections.cc
 * @brief Maintain paired curve parameters and coincident endpoint flags.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "intersections.h"
#include "../storage.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Search the accepted contacts for the nearest candidate within the range.
 * @param rangeStart Lower limit of the search interval.
 * @param rangeEnd Upper limit of the search interval.
 * @param testPt Candidate point in path coordinates.
 * @param closestDist Receives the smallest separation found.
 * @return Index of the closest accepted contact, or minus one if none qualify.
 */
int Intersections::ClosestTo(
    double             rangeStart,
    double             rangeEnd,
    const DoublePoint& testPt,
    double*            closestDist) const {
    int closest  = -1;
    *closestDist = kScalarMax;
    for (int index = 0; index < used_; ++index) {
        if (!Between(rangeStart, t_[0][index], rangeEnd)) {
            continue;
        }
        const DoublePoint& iPt  = pt_[index];
        double             dist = testPt.DistanceSquared(iPt);
        if (*closestDist > dist) {
            *closestDist = dist;
            closest      = index;
        }
    }
    return closest;
}

/**
 * @brief Reverse the orientation of the parameter mapping.
 */
void Intersections::Flip() {
    for (int index = 0; index < used_; ++index) {
        t_[1][index] = 1 - t_[1][index];
    }
}

/**
 * @brief Place a candidate in geometric order and reconcile duplicate entries.
 * @param one First scalar operand.
 * @param two Second scalar operand.
 * @param pt Candidate position in path coordinates.
 * @return Index of the stored contact, or a negative value if rejected.
 */
int Intersections::Insert(double one, double two, const DoublePoint& pt) {
    if (is_coincident_[0] == 3 && Between(t_[0][0], one, t_[0][1])) {
        /*
         * For now, don't allow a mix of coincident and non-coincident intersections
         */
        return -1;
    }

    int index;
    for (index = 0; index < used_; ++index) {
        double oldOne = t_[0][index];
        double oldTwo = t_[1][index];
        if (one == oldOne && two == oldTwo) {
            return -1;
        }
        if (MoreRoughlyEqual(oldOne, one) && MoreRoughlyEqual(oldTwo, two)) {
            if ((!PreciselyZero(one) || PreciselyZero(oldOne)) &&
                (!PreciselyEqual(one, 1) || PreciselyEqual(oldOne, 1)) &&
                (!PreciselyZero(two) || PreciselyZero(oldTwo)) &&
                (!PreciselyEqual(two, 1) || PreciselyEqual(oldTwo, 1))) {
                return -1;
            }

            /*
             * remove this and reinsert below in case replacing would make list unsorted
             */
            int remaining = used_ - index - 1;
            memmove(&pt_[index], &pt_[index + 1], sizeof(pt_[0]) * remaining);
            memmove(&t_[0][index], &t_[0][index + 1], sizeof(t_[0][0]) * remaining);
            memmove(&t_[1][index], &t_[1][index + 1], sizeof(t_[1][0]) * remaining);
            int clearMask = ~((1 << index) - 1);
            is_coincident_[0] -= (is_coincident_[0] >> 1) & clearMask;
            is_coincident_[1] -= (is_coincident_[1] >> 1) & clearMask;
            --used_;
            break;
        }
    }
    for (index = 0; index < used_; ++index) {
        if (t_[0][index] > one) {
            break;
        }
    }
    if (used_ >= max_) {
        /*
         * be propagated all the way back down to the caller, and return failure.
         */
        used_ = 0;
        return 0;
    }
    int remaining = used_ - index;
    if (remaining > 0) {
        memmove(&pt_[index + 1], &pt_[index], sizeof(pt_[0]) * remaining);
        memmove(&t_[0][index + 1], &t_[0][index], sizeof(t_[0][0]) * remaining);
        memmove(&t_[1][index + 1], &t_[1][index], sizeof(t_[1][0]) * remaining);
        int clearMask = ~((1 << index) - 1);
        is_coincident_[0] += is_coincident_[0] & clearMask;
        is_coincident_[1] += is_coincident_[1] & clearMask;
    }
    pt_[index] = pt;
    if (one < 0 || one > 1) {
        return -1;
    }
    if (two < 0 || two > 1) {
        return -1;
    }
    t_[0][index] = one;
    t_[1][index] = two;
    ++used_;

    return index;
}

/**
 * @brief Store a pair of nearly matching positions at a contact.
 * @param one First scalar operand.
 * @param two Second scalar operand.
 * @param pt1 First control of the candidate edge.
 * @param pt2 Second control of the candidate edge.
 */
void Intersections::InsertNear(
    double             one,
    double             two,
    const DoublePoint& pt1,
    const DoublePoint& pt2) {
    nearly_same_[one ? 1 : 0] = true;
    (void)Insert(one, two, pt1);
    pt2_[one ? 1 : 0] = pt2;
}

/**
 * @brief Insert the coincident.
 * @param one First scalar operand.
 * @param two Second scalar operand.
 * @param pt Candidate position in path coordinates.
 * @return Index of the overlap endpoint in the contact array.
 */
int Intersections::InsertCoincident(double one, double two, const DoublePoint& pt) {
    int index = InsertSwap(one, two, pt);
    if (index >= 0) {
        SetCoincident(index);
    }
    return index;
}

/**
 * @brief Mark the interval as part of a shared boundary.
 * @param index Zero-based position in the active range.
 */
void Intersections::SetCoincident(int index) {
    int bit = 1 << index;
    is_coincident_[0] |= bit;
    is_coincident_[1] |= bit;
}

/**
 * @brief Combine compatible entries while preserving their incident links.
 * @param a First scalar operand.
 * @param aIndex Control index on the first curve.
 * @param b Third scalar operand.
 * @param bIndex Control index on the second curve.
 */
void Intersections::Merge(const Intersections& a, int aIndex, const Intersections& b, int bIndex) {
    this->Reset();
    t_[0][0] = a.t_[0][aIndex];
    t_[1][0] = b.t_[0][bIndex];
    pt_[0]   = a.pt_[aIndex];
    pt2_[0]  = b.pt_[bIndex];
    used_    = 1;
}

/**
 * @brief Select the control farthest from the reference chord.
 * @param rangeStart Lower limit of the search interval.
 * @param rangeEnd Upper limit of the search interval.
 * @param origin Reference point for the orientation calculation.
 * @return Index of the most distant control.
 */
int Intersections::MostOutside(double rangeStart, double rangeEnd, const DoublePoint& origin)
    const {
    int result = -1;
    for (int index = 0; index < used_; ++index) {
        if (!Between(rangeStart, t_[0][index], rangeEnd)) {
            continue;
        }
        if (result < 0) {
            result = index;
            continue;
        }
        DoubleVector best = pt_[result] - origin;
        DoubleVector test = pt_[index] - origin;
        if (test.CrossCheck(best) < 0) {
            result = index;
        }
    }
    return result;
}

/**
 * @brief Unlink one interval from the active chain.
 * @param index Zero-based position in the active range.
 */
void Intersections::RemoveOne(int index) {
    int remaining = --used_ - index;
    if (remaining <= 0) {
        return;
    }
    memmove(&pt_[index], &pt_[index + 1], sizeof(pt_[0]) * remaining);
    memmove(&t_[0][index], &t_[0][index + 1], sizeof(t_[0][0]) * remaining);
    memmove(&t_[1][index], &t_[1][index + 1], sizeof(t_[1][0]) * remaining);
    int coBit = is_coincident_[0] & (1 << index);
    is_coincident_[0] -= ((is_coincident_[0] >> 1) & ~((1 << index) - 1)) + coBit;

    is_coincident_[1] -= ((is_coincident_[1] >> 1) & ~((1 << index) - 1)) + coBit;
}

}
