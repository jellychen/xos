/**
 * @file intersections.h
 * @brief Maintain paired curve parameters and coincident endpoint flags.
 */

/*
 * Copyright 2012 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_INTERSECTION_INTERSECTIONS_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_INTERSECTION_INTERSECTIONS_H

#include "../curve/arithmetic.h"
#include "../curve/conic.h"
#include "../curve/cubic.h"
#include "../curve/line.h"
#include "../curve/point.h"
#include "../curve/quad.h"
#include "../storage.h"
#include "parameter-curve.h"

namespace XOS::Picasso::Detail::Boolean {

struct DoubleRect;

/**
 * @brief Keeps contacts ordered by parameter together with both preimages.
 */
class Intersections {
public:

    /**
     * @brief Start an empty list of paired intersection parameters.
     */
    Intersections() : swap_(0) {
        ZeroBytes(pt_, sizeof(pt_));
        ZeroBytes(pt2_, sizeof(pt2_));
        ZeroBytes(t_, sizeof(t_));
        ZeroBytes(nearly_same_, sizeof(nearly_same_));
        Reset();

        /*
         * require that the caller set the max
         */
        max_ = 0;
    }

    /**
     * @brief Access an indexed component of the stored geometry.
     * @param n Zero-based component index.
     * @return The indexed component, borrowed for reference results.
     */
    std::span<const double> operator[](int n) const {
        return t_[n];
    }

    /**
     * @brief Choose whether nearby endpoints are eligible for snapping.
     * @param nearAllowed Whether approximate endpoint matches are acceptable.
     */
    void AllowNear(bool nearAllowed) {
        allow_near_ = nearAllowed;
    }

    /**
     * @brief Clear the registry of overlapping intervals.
     * @param index Zero-based position in the active range.
     */
    void ClearCoincidence(int index) {
        int bit = 1 << index;
        is_coincident_[0] &= ~bit;
        is_coincident_[1] &= ~bit;
    }

    /**
     * @brief Record contacts with a horizontal edge.
     * @param a Source control sequence.
     * @param weight Middle control weight, ignored for polynomial segments.
     * @param left Lower horizontal limit in path units.
     * @param right Upper horizontal limit in path units.
     * @param y Vertical coordinate or scalar component.
     * @param flipped Whether the axis-aligned segment runs in reverse.
     * @return Number of accepted contacts.
     */
    int ConicHorizontal(
        const FloatPoint a[3],
        Scalar           weight,
        Scalar           left,
        Scalar           right,
        Scalar           y,
        bool             flipped) {
        DConic conic;
        conic.Set(a, weight);
        max_ = 2;
        return Horizontal(conic, left, right, y, flipped);
    }

    /**
     * @brief Record contacts with a vertical edge.
     * @param a Source control sequence.
     * @param weight Middle control weight, ignored for polynomial segments.
     * @param top Lower vertical limit in path units.
     * @param bottom Upper vertical limit in path units.
     * @param x Horizontal coordinate or scalar component.
     * @param flipped Whether the axis-aligned segment runs in reverse.
     * @return Number of accepted contacts.
     */
    int ConicVertical(
        const FloatPoint a[3],
        Scalar           weight,
        Scalar           top,
        Scalar           bottom,
        Scalar           x,
        bool             flipped) {
        DConic conic;
        conic.Set(a, weight);
        max_ = 2;
        return Vertical(conic, top, bottom, x, flipped);
    }

    /**
     * @brief Record contacts with a straight edge.
     * @param a Source control sequence.
     * @param weight Middle control weight, ignored for polynomial segments.
     * @param b Source control sequence.
     * @return Number of accepted contacts.
     */
    int ConicLine(const FloatPoint a[3], Scalar weight, const FloatPoint b[2]) {
        DConic conic;
        conic.Set(a, weight);
        DLine line;
        line.Set(b);

        /*
         * 2;  permit small coincident segment + non-coincident intersection
         */
        max_ = 3;
        return Intersect(conic, line);
    }

    /**
     * @brief Record contacts with a horizontal edge.
     * @param a Source control sequence.
     * @param left Lower horizontal limit in path units.
     * @param right Upper horizontal limit in path units.
     * @param y Vertical coordinate or scalar component.
     * @param flipped Whether the axis-aligned segment runs in reverse.
     * @return Number of accepted contacts.
     */
    int CubicHorizontal(const FloatPoint a[4], Scalar left, Scalar right, Scalar y, bool flipped) {
        DCubic cubic;
        cubic.Set(a);
        max_ = 3;
        return Horizontal(cubic, left, right, y, flipped);
    }

    /**
     * @brief Record contacts with a vertical edge.
     * @param a Source control sequence.
     * @param top Lower vertical limit in path units.
     * @param bottom Upper vertical limit in path units.
     * @param x Horizontal coordinate or scalar component.
     * @param flipped Whether the axis-aligned segment runs in reverse.
     * @return Number of accepted contacts.
     */
    int CubicVertical(const FloatPoint a[4], Scalar top, Scalar bottom, Scalar x, bool flipped) {
        DCubic cubic;
        cubic.Set(a);
        max_ = 3;
        return Vertical(cubic, top, bottom, x, flipped);
    }

    /**
     * @brief Record contacts with a straight edge.
     * @param a Source control sequence.
     * @param b Source control sequence.
     * @return Number of accepted contacts.
     */
    int CubicLine(const FloatPoint a[4], const FloatPoint b[2]) {
        DCubic cubic;
        cubic.Set(a);
        DLine line;
        line.Set(b);
        max_ = 3;
        return Intersect(cubic, line);
    }

    /**
     * @brief Check whether the given parameter already has a split.
     * @param t Normalized curve parameter.
     * @return True when a split already exists at this parameter.
     */
    bool HasT(double t) const {
        return used_ > 0 && (t == 0 ? t_[0][0] == 0 : t_[0][used_ - 1] == 1);
    }

    /**
     * @brief Look for the matching parameter on the opposite fragment.
     * @param t Normalized curve parameter.
     * @return True when the opposite curve has a corresponding split.
     */
    bool HasOppT(double t) const {
        return used_ > 0 && (t_[1][0] == t || t_[1][used_ - 1] == t);
    }

    /**
     * @brief Record a contact with exchanged parameter columns when necessary.
     * @param one First scalar operand.
     * @param two Second scalar operand.
     * @param pt Candidate position in path coordinates.
     * @return Contact index in the selected parameter order.
     */
    int InsertSwap(double one, double two, const DoublePoint& pt) {
        if (swap_) {
            return Insert(two, one, pt);
        } else {
            return Insert(one, two, pt);
        }
    }

    /**
     * @brief Test whether the geometry is coincident.
     * @param index Zero-based position in the active range.
     * @return True when the geometry is coincident.
     */
    bool IsCoincident(int index) {
        return (is_coincident_[0] & 1 << index) != 0;
    }

    /**
     * @brief Record contacts with a horizontal edge.
     * @param a Source control sequence.
     * @param left Lower horizontal limit in path units.
     * @param right Upper horizontal limit in path units.
     * @param y Vertical coordinate or scalar component.
     * @param flipped Whether the axis-aligned segment runs in reverse.
     * @return Number of accepted contacts.
     */
    int LineHorizontal(const FloatPoint a[2], Scalar left, Scalar right, Scalar y, bool flipped) {
        DLine line;
        line.Set(a);
        max_ = 2;
        return Horizontal(line, left, right, y, flipped);
    }

    /**
     * @brief Record contacts with a vertical edge.
     * @param a Source control sequence.
     * @param top Lower vertical limit in path units.
     * @param bottom Upper vertical limit in path units.
     * @param x Horizontal coordinate or scalar component.
     * @param flipped Whether the axis-aligned segment runs in reverse.
     * @return Number of accepted contacts.
     */
    int LineVertical(const FloatPoint a[2], Scalar top, Scalar bottom, Scalar x, bool flipped) {
        DLine line;
        line.Set(a);
        max_ = 2;
        return Vertical(line, top, bottom, x, flipped);
    }

    /**
     * @brief Record contacts with a straight edge.
     * @param a Source control sequence.
     * @param b Source control sequence.
     * @return Number of accepted contacts.
     */
    int LineLine(const FloatPoint a[2], const FloatPoint b[2]) {
        DLine aLine, bLine;
        aLine.Set(a);
        bLine.Set(b);
        max_ = 2;
        return Intersect(aLine, bLine);
    }

    /**
     * @brief Check whether contact coordinates differ only within rounding tolerance.
     * @param index Zero-based position in the active range.
     * @return True when the two contact positions differ only within tolerance.
     */
    bool NearlySame(int index) const {
        return nearly_same_[index];
    }

    /**
     * @brief Read the position in path coordinates.
     * @param index Zero-based position in the active range.
     * @return Borrowed position in path coordinates within this operation.
     */
    const DoublePoint& Pt(int index) const {
        return pt_[index];
    }

    /**
     * @brief Read the alternate location of a near contact.
     * @param index Zero-based position in the active range.
     * @return Borrowed alternate location of a near contact within this operation.
     */
    const DoublePoint& Pt2(int index) const {
        return pt2_[index];
    }

    /**
     * @brief Record contacts with a horizontal edge.
     * @param a Source control sequence.
     * @param left Lower horizontal limit in path units.
     * @param right Upper horizontal limit in path units.
     * @param y Vertical coordinate or scalar component.
     * @param flipped Whether the axis-aligned segment runs in reverse.
     * @return Number of accepted contacts.
     */
    int QuadHorizontal(const FloatPoint a[3], Scalar left, Scalar right, Scalar y, bool flipped) {
        DQuad quad;
        quad.Set(a);
        max_ = 2;
        return Horizontal(quad, left, right, y, flipped);
    }

    /**
     * @brief Record contacts with a vertical edge.
     * @param a Source control sequence.
     * @param top Lower vertical limit in path units.
     * @param bottom Upper vertical limit in path units.
     * @param x Horizontal coordinate or scalar component.
     * @param flipped Whether the axis-aligned segment runs in reverse.
     * @return Number of accepted contacts.
     */
    int QuadVertical(const FloatPoint a[3], Scalar top, Scalar bottom, Scalar x, bool flipped) {
        DQuad quad;
        quad.Set(a);
        max_ = 2;
        return Vertical(quad, top, bottom, x, flipped);
    }

    /**
     * @brief Record contacts with a straight edge.
     * @param a Source control sequence.
     * @param b Source control sequence.
     * @return Number of accepted contacts.
     */
    int QuadLine(const FloatPoint a[3], const FloatPoint b[2]) {
        DQuad quad;
        quad.Set(a);
        DLine line;
        line.Set(b);
        return Intersect(quad, line);
    }

    /*
     * leaves swap, max alone
     */

    /**
     * @brief Restore the initial state for another input.
     */
    void Reset() {
        allow_near_ = true;
        used_       = 0;
        ZeroBytes(is_coincident_, sizeof(is_coincident_));
    }

    /**
     * @brief Replace the stored geometry with the supplied components.
     * @param swap Whether to exchange the parameter columns.
     * @param tIndex Index into the stored parameter array.
     * @param t Normalized curve parameter.
     */
    void Set(bool swap, int tIndex, double t) {
        t_[(int)swap][tIndex] = t;
    }

    /**
     * @brief Limit the contact count for the active degree pair.
     * @param max Upper bound for the active range.
     */
    void SetMax(int max) {
        max_ = max;
    }

    /**
     * @brief Read the parameter column order.
     * @return True when contact parameters are stored in reverse operand order.
     */
    bool Swapped() const {
        return swap_;
    }

    /**
     * @brief Read the number of accepted contacts.
     * @return Number of accepted contacts.
     */
    int Used() const {
        return used_;
    }

    /**
     * @brief Undo the small extension of the search interval.
     * @param index Zero-based position in the active range.
     * @return True when the restored parameter remains inside the unit interval.
     */
    bool UnBumpT(int index) {
        t_[0][index] = t_[0][index] * (1 + kBumpEpsilon * 2) - kBumpEpsilon;
        if (!Between(0, t_[0][index], 1)) {
            used_ = 0;
            return false;
        }
        return true;
    }

    /**
     * @brief Search the accepted contacts for the nearest candidate within the range.
     * @param rangeStart Lower limit of the search interval.
     * @param rangeEnd Upper limit of the search interval.
     * @param testPt Candidate point in path coordinates.
     * @param closestDist Receives the smallest separation found.
     * @return Index of the closest accepted contact, or minus one if none qualify.
     */
    int ClosestTo(
        double             rangeStart,
        double             rangeEnd,
        const DoublePoint& testPt,
        double*            closestDist) const;

    /**
     * @brief Reverse the orientation of the parameter mapping.
     */
    void Flip();

    /**
     * @brief Record contacts with a horizontal edge.
     * @param line Directed line used for projection or intersection.
     * @param left Lower horizontal limit in path units.
     * @param right Upper horizontal limit in path units.
     * @param y Vertical coordinate or scalar component.
     * @param flipped Whether the axis-aligned segment runs in reverse.
     * @return Number of accepted contacts.
     */
    int Horizontal(const DLine& line, double left, double right, double y, bool flipped);

    /**
     * @brief Record contacts with a horizontal edge.
     * @param quad Quadratic controls in path order.
     * @param left Lower horizontal limit in path units.
     * @param right Upper horizontal limit in path units.
     * @param y Vertical coordinate or scalar component.
     * @param flipped Whether the axis-aligned segment runs in reverse.
     * @return Number of accepted contacts.
     */
    int Horizontal(const DQuad& quad, double left, double right, double y, bool flipped);

    /**
     * @brief Record contacts with a horizontal edge.
     * @param conic Rational quadratic controls and weight.
     * @param left Lower horizontal limit in path units.
     * @param right Upper horizontal limit in path units.
     * @param y Vertical coordinate or scalar component.
     * @param flipped Whether the axis-aligned segment runs in reverse.
     * @return Number of accepted contacts.
     */
    int Horizontal(const DConic& conic, double left, double right, double y, bool flipped);

    /**
     * @brief Record contacts with a horizontal edge.
     * @param cubic Cubic controls in path order.
     * @param left Lower horizontal limit in path units.
     * @param right Upper horizontal limit in path units.
     * @param y Vertical coordinate or scalar component.
     * @param flipped Whether the axis-aligned segment runs in reverse.
     * @return Number of accepted contacts.
     */
    int Horizontal(const DCubic& cubic, double left, double right, double y, bool flipped);

    /**
     * @brief Solve the curve coordinate equation on a fixed axis.
     * @param line Directed line used for projection or intersection.
     * @param y Vertical coordinate or scalar component.
     * @return Parameter at the horizontal crossing.
     */
    static double HorizontalIntercept(const DLine& line, double y);

    /**
     * @brief Solve the curve coordinate equation on a fixed axis.
     * @param quad Quadratic controls in path order.
     * @param y Vertical coordinate or scalar component.
     * @param roots Caller storage for distinct real solutions.
     * @return Number of accepted contacts.
     */
    static int HorizontalIntercept(const DQuad& quad, Scalar y, double* roots);

    /**
     * @brief Solve the curve coordinate equation on a fixed axis.
     * @param conic Rational quadratic controls and weight.
     * @param y Vertical coordinate or scalar component.
     * @param roots Caller storage for distinct real solutions.
     * @return Number of accepted contacts.
     */
    static int HorizontalIntercept(const DConic& conic, Scalar y, double* roots);

    /*
     * FIXME : does not respect swap
     */

    /**
     * @brief Place a candidate in geometric order and reconcile duplicate entries.
     * @param one First scalar operand.
     * @param two Second scalar operand.
     * @param pt Candidate position in path coordinates.
     * @return Index of the stored contact, or a negative value if rejected.
     */
    int Insert(double one, double two, const DoublePoint& pt);

    /**
     * @brief Store a pair of nearly matching positions at a contact.
     * @param one First scalar operand.
     * @param two Second scalar operand.
     * @param pt1 First control of the candidate edge.
     * @param pt2 Second control of the candidate edge.
     */
    void InsertNear(double one, double two, const DoublePoint& pt1, const DoublePoint& pt2);

    /*
     * start if index == 0 : end if index == 1
     */

    /**
     * @brief Insert the coincident.
     * @param one First scalar operand.
     * @param two Second scalar operand.
     * @param pt Candidate position in path coordinates.
     * @return Index of the overlap endpoint in the contact array.
     */
    int InsertCoincident(double one, double two, const DoublePoint& pt);

    /**
     * @brief Compute the common geometry of the supplied operands.
     * @param a Line endpoints in path units.
     * @param b Line endpoints in path units.
     * @return Number of accepted contacts.
     */
    int Intersect(const DLine& a, const DLine& b);

    /**
     * @brief Compute the common geometry of the supplied operands.
     * @param quad Quadratic controls in path order.
     * @param line Directed line used for projection or intersection.
     * @return Number of accepted contacts.
     */
    int Intersect(const DQuad& quad, const DLine& line);

    /**
     * @brief Compute the common geometry of the supplied operands.
     * @param q1 First quadratic in the pair.
     * @param q2 Second quadratic in the pair.
     * @return Number of accepted contacts.
     */
    int Intersect(const DQuad& q1, const DQuad& q2);

    /**
     * @brief Compute the common geometry of the supplied operands.
     * @param conic Rational quadratic controls and weight.
     * @param line Directed line used for projection or intersection.
     * @return Number of accepted contacts.
     */
    int Intersect(const DConic& conic, const DLine& line);

    /**
     * @brief Compute the common geometry of the supplied operands.
     * @param c First scalar operand.
     * @param q Control geometry in path coordinates.
     * @return Number of accepted contacts.
     */
    int Intersect(const DConic& c, const DQuad& q);

    /**
     * @brief Compute the common geometry of the supplied operands.
     * @param c1 First curve in the contact pair.
     * @param c2 Second curve in the contact pair.
     * @return Number of accepted contacts.
     */
    int Intersect(const DConic& c1, const DConic& c2);

    /**
     * @brief Compute the common geometry of the supplied operands.
     * @param cubic Cubic controls in path order.
     * @param line Directed line used for projection or intersection.
     * @return Number of accepted contacts.
     */
    int Intersect(const DCubic& cubic, const DLine& line);

    /**
     * @brief Compute the common geometry of the supplied operands.
     * @param c Control geometry in path coordinates.
     * @param q Control geometry in path coordinates.
     * @return Number of accepted contacts.
     */
    int Intersect(const DCubic& c, const DQuad& q);

    /**
     * @brief Compute the common geometry of the supplied operands.
     * @param cu Control geometry in path coordinates.
     * @param co Second scalar operand.
     * @return Number of accepted contacts.
     */
    int Intersect(const DCubic& cu, const DConic& co);

    /**
     * @brief Compute the common geometry of the supplied operands.
     * @param c1 First curve in the contact pair.
     * @param c2 Second curve in the contact pair.
     * @return Number of accepted contacts.
     */
    int Intersect(const DCubic& c1, const DCubic& c2);

    /**
     * @brief Solve for contacts between this curve and a directed line.
     * @param a Line endpoints in path units.
     * @param b Line endpoints in path units.
     * @return Number of accepted contacts.
     */
    int IntersectRay(const DLine& a, const DLine& b);

    /**
     * @brief Solve for contacts between this curve and a directed line.
     * @param quad Quadratic controls in path order.
     * @param line Directed line used for projection or intersection.
     * @return Number of accepted contacts.
     */
    int IntersectRay(const DQuad& quad, const DLine& line);

    /**
     * @brief Solve for contacts between this curve and a directed line.
     * @param conic Rational quadratic controls and weight.
     * @param line Directed line used for projection or intersection.
     * @return Number of accepted contacts.
     */
    int IntersectRay(const DConic& conic, const DLine& line);

    /**
     * @brief Solve for contacts between this curve and a directed line.
     * @param cubic Cubic controls in path order.
     * @param line Directed line used for projection or intersection.
     * @return Number of accepted contacts.
     */
    int IntersectRay(const DCubic& cubic, const DLine& line);

    /**
     * @brief Solve for contacts between this curve and a directed line.
     * @param tCurve Curve participating in interval refinement.
     * @param line Directed line used for projection or intersection.
     * @return Number of accepted contacts.
     */
    int IntersectRay(const TCurve& tCurve, const DLine& line) {
        return tCurve.IntersectRay(this, line);
    }

    /**
     * @brief Combine compatible entries while preserving their incident links.
     * @param a First scalar operand.
     * @param aIndex Control index on the first curve.
     * @param b Third scalar operand.
     * @param bIndex Control index on the second curve.
     */
    void Merge(const Intersections& a, int aIndex, const Intersections& b, int bIndex);

    /**
     * @brief Select the control farthest from the reference chord.
     * @param rangeStart Lower limit of the search interval.
     * @param rangeEnd Upper limit of the search interval.
     * @param origin Reference point for the orientation calculation.
     * @return Index of the most distant control.
     */
    int MostOutside(double rangeStart, double rangeEnd, const DoublePoint& origin) const;

    /**
     * @brief Unlink one interval from the active chain.
     * @param index Zero-based position in the active range.
     */
    void RemoveOne(int index);

    /**
     * @brief Mark the interval as part of a shared boundary.
     * @param index Zero-based position in the active range.
     */
    void SetCoincident(int index);

    /**
     * @brief Record contacts with a vertical edge.
     * @param line Directed line used for projection or intersection.
     * @param top Lower vertical limit in path units.
     * @param bottom Upper vertical limit in path units.
     * @param x Horizontal coordinate or scalar component.
     * @param flipped Whether the axis-aligned segment runs in reverse.
     * @return Number of accepted contacts.
     */
    int Vertical(const DLine& line, double top, double bottom, double x, bool flipped);

    /**
     * @brief Record contacts with a vertical edge.
     * @param quad Quadratic controls in path order.
     * @param top Lower vertical limit in path units.
     * @param bottom Upper vertical limit in path units.
     * @param x Horizontal coordinate or scalar component.
     * @param flipped Whether the axis-aligned segment runs in reverse.
     * @return Number of accepted contacts.
     */
    int Vertical(const DQuad& quad, double top, double bottom, double x, bool flipped);

    /**
     * @brief Record contacts with a vertical edge.
     * @param conic Rational quadratic controls and weight.
     * @param top Lower vertical limit in path units.
     * @param bottom Upper vertical limit in path units.
     * @param x Horizontal coordinate or scalar component.
     * @param flipped Whether the axis-aligned segment runs in reverse.
     * @return Number of accepted contacts.
     */
    int Vertical(const DConic& conic, double top, double bottom, double x, bool flipped);

    /**
     * @brief Record contacts with a vertical edge.
     * @param cubic Cubic controls in path order.
     * @param top Lower vertical limit in path units.
     * @param bottom Upper vertical limit in path units.
     * @param x Horizontal coordinate or scalar component.
     * @param flipped Whether the axis-aligned segment runs in reverse.
     * @return Number of accepted contacts.
     */
    int Vertical(const DCubic& cubic, double top, double bottom, double x, bool flipped);

    /**
     * @brief Solve the curve coordinate equation on a fixed axis.
     * @param line Directed line used for projection or intersection.
     * @param x Horizontal coordinate or scalar component.
     * @return Parameter at the vertical crossing.
     */
    static double VerticalIntercept(const DLine& line, double x);

    /**
     * @brief Solve the curve coordinate equation on a fixed axis.
     * @param quad Quadratic controls in path order.
     * @param x Horizontal coordinate or scalar component.
     * @param roots Caller storage for distinct real solutions.
     * @return Number of accepted contacts.
     */
    static int VerticalIntercept(const DQuad& quad, Scalar x, double* roots);

    /**
     * @brief Solve the curve coordinate equation on a fixed axis.
     * @param conic Rational quadratic controls and weight.
     * @param x Horizontal coordinate or scalar component.
     * @param roots Caller storage for distinct real solutions.
     * @return Number of accepted contacts.
     */
    static int VerticalIntercept(const DConic& conic, Scalar x, double* roots);

private:

    /**
     * @brief Remove duplicate endpoint hits from nearly parallel lines.
     * @param parallel Whether the supporting lines are parallel.
     */
    void CleanUpParallelLines(bool parallel);

    /**
     * @brief Evaluate contact positions from the stored parameters.
     * @param line Directed line used for projection or intersection.
     * @param used Number of accepted contacts.
     */
    void ComputePoints(const DLine& line, int used);

    /**
     * @brief Positions ordered by the first input parameter.
     */
    DoublePoint pt_[13];

    /*
     * used by nearly same to store alternate intersection point
     */

    /**
     * @brief Alternate coordinate for a nearly coincident contact.
     */
    DoublePoint pt2_[2];

    /**
     * @brief Parameter columns for the two input curves indexed by contact.
     */
    double t_[2][13];

    /*
     * bit set for each curve's coincident T
     */

    /**
     * @brief Bit mask identifying entries on a shared interval.
     */
    uint16_t is_coincident_[2];

    /*
     * true if end points nearly match
     */

    /**
     * @brief Mask of contacts with distinct but numerically close coordinates.
     */
    bool nearly_same_[2];

    /**
     * @brief Number of occupied contact slots.
     */
    unsigned char used_;

    /**
     * @brief Upper bound on accepted contacts for the current degree pair.
     */
    unsigned char max_;

    /**
     * @brief Whether near-endpoint contacts may be snapped to a shared vertex.
     */
    bool allow_near_;

    /**
     * @brief Whether to exchange the two parameter columns when recording contacts.
     */
    bool swap_;
};

}

#endif
