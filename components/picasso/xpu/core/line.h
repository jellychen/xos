/**
 * @file line.h
 * @brief Sweep geometry for line.
 */

/*
 * Copyright 2015 Google Inc.
 * Adapted from the Ganesh triangulators in Skia m144 under the BSD license in LICENSE.
 */

#ifndef XOS_PICASSO_XPU_CORE_LINE_H
#define XOS_PICASSO_XPU_CORE_LINE_H

#include "vertex.h"

namespace XOS::Picasso::Xpu::Detail::Mesh {

/**
 * @brief Implicit supporting line with double precision coefficients.
 */
struct Triangulator::Line {
    /**
     * @brief Initialize an implicit supporting line with double precision coefficients.
     * @param a Horizontal coefficient of the implicit line.
     * @param b Vertical coefficient of the implicit line.
     * @param c Constant term of the implicit line.
     */
    Line(double a, double b, double c) : a_(a), b_(b), c_(c) {
    }

    /**
     * @brief Initialize an implicit supporting line with double precision coefficients.
     * @param p Device position in pixels.
     * @param q Second endpoint in device pixels.
     */
    Line(Vertex* p, Vertex* q) : Line(p->point_, q->point_) {
    }

    /**
     * @brief Initialize an implicit supporting line with double precision coefficients.
     * @param p Device position in pixels.
     * @param q Second endpoint in device pixels.
     */
    Line(const FloatPoint& p, const FloatPoint& q)
        : a_(static_cast<double>(q.y_) - p.y_),
          b_(static_cast<double>(p.x_) - q.x_),
          c_(static_cast<double>(p.y_) * q.x_ - static_cast<double>(p.x_) * q.y_) {
    }

    /**
     * @brief Evaluate the signed implicit line equation at a device point.
     * @param p Device position in pixels.
     * @return Signed line value, zero on the supporting line.
     */
    double Dist(const FloatPoint& p) const {
        return a_ * p.x_ + b_ * p.y_ + c_;
    }

    /**
     * @brief Scale all coefficients of the implicit line.
     * @param v Common multiplier for the three coefficients.
     * @return Scaled line with the same zero set for a nonzero multiplier.
     */
    Line operator*(double v) const {
        return Line(a_ * v, b_ * v, c_ * v);
    }

    /**
     * @brief Measure the squared length of the implicit line normal.
     * @return Squared normal length.
     */
    double MagSq() const {
        return a_ * a_ + b_ * b_;
    }

    /**
     * @brief Scale a nonzero line normal to unit length.
     */
    void Normalize() {
        double len = sqrt(this->MagSq());
        if (len == 0.0) {
            return;
        }
        double scale = 1.0f / len;
        a_ *= scale;
        b_ *= scale;
        c_ *= scale;
    }

    /**
     * @brief Compare normalized line coefficients within the join tolerance.
     * @param o Normalized line to compare.
     * @return True when both normalized normals agree within the join tolerance.
     */
    bool NearParallel(const Line& o) const {
        return fabs(o.a_ - a_) < 0.00001 && fabs(o.b_ - b_) < 0.00001;
    }

    /*
     * Compute the intersection of two (infinite) Lines.
     */

    /**
     * @brief Solve for a common point of the two primitives.
     * @param other Second primitive in the comparison.
     * @param point Intersection position in device pixels.
     * @return True for a finite intersection.
     */
    bool Intersect(const Line& other, FloatPoint* point) const;

    /**
     * @brief Reuse an intersection scale for the two parallel offsets of a join.
     * @param other Second supporting line.
     * @param scale Reciprocal of the nonzero determinant of the two normals.
     * @param point Output position on the quarter-pixel lattice.
     * @return True if the resulting point is finite.
     */
    [[nodiscard]] bool IntersectScaled(const Line& other, double scale, FloatPoint* point) const;

    /**
     * @brief Horizontal, vertical and constant coefficients of the implicit line.
     */
    double a_, b_, c_;
};

}

#endif
