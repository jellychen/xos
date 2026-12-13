/**
 * @file contact.h
 * @brief Candidate contact measured along a perpendicular ray.
 */

/*
 * Copyright 2014 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_INTERSECTION_CONTACT_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_INTERSECTION_CONTACT_H

#include "../curve/point.h"

namespace XOS::Picasso::Detail::Boolean {

class Intersections;
class TCurve;
class TSect;
class TSpan;
struct DLine;

/**
 * @brief Relates a fragment endpoint to its perpendicular projection on the other curve.
 */
class TCoincident {
public:

    /**
     * @brief Initialize the projected contact at an interval endpoint.
     */
    TCoincident() {
        this->Init();
    }

    /**
     * @brief Compare the candidate with the stored projection.
     * @return True when the projection matches the requested contact.
     */
    bool IsMatch() const {
        return ToBool(match_);
    }

    /**
     * @brief Initialize the state required before the first traversal.
     */
    void Init() {
        perp_t_     = -1;
        match_      = false;
        perp_pt_.x_ = perp_pt_.y_ = kScalarNaN;
    }

    /**
     * @brief Tag the paired intervals as overlapping.
     */
    void MarkCoincident() {
        if (!match_) {
            perp_t_ = -1;
        }
        match_ = true;
    }

    /**
     * @brief Read the projection onto the opposite curve.
     * @return Borrowed projection onto the opposite curve within this operation.
     */
    const DoublePoint& PerpPt() const {
        return perp_pt_;
    }

    /**
     * @brief Read the parameter at the foot of the perpendicular.
     * @return Parameter at the foot of the perpendicular.
     */
    double PerpT() const {
        return perp_t_;
    }

    /**
     * @brief Record the perpendicular projection on the opposite curve.
     * @param c1 First curve in the contact pair.
     * @param t Normalized curve parameter.
     * @param cPt Candidate curve position.
     * @param c2 Second curve in the contact pair.
     */
    void SetPerp(const TCurve& c1, double t, const DoublePoint& cPt, const TCurve& c2);

private:

    /**
     * @brief Foot of the perpendicular on the opposite fragment.
     */
    DoublePoint perp_pt_;

    /*
     * perpendicular intersection on opposite curve
     */

    /**
     * @brief Parameter of the projection on the opposite curve.
     */
    double perp_t_;

    /**
     * @brief Candidate paired with this contact.
     */
    bool match_;
};

}

#endif
