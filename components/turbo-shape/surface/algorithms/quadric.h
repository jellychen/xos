/**
 * @file quadric.h
 * @brief Quadric used by decimation.
 */

#ifndef TS_SURFACE_ALGORITHMS_QUADRIC_H
#define TS_SURFACE_ALGORITHMS_QUADRIC_H

#include "decimation.h"
#include "misc.h"
#include "normals.h"

namespace XOS::TS::Surface::Detail {

/**
 * @brief Quadric for halfedge connectivity.
 */
class Quadric {
public:

    /**
     * @brief Construct quadric from upper triangle of symmetric 4x4 matrix.
     * @param a First operand.
     * @param b Second operand.
     * @param c Third operand.
     * @param d Distance or scalar coefficient.
     * @param e Element index.
     * @param f Face index.
     * @param g Double used for this operation.
     * @param h Height or step length.
     * @param i Element index.
     * @param j Second element index.
     */
    Quadric(
        double a,
        double b,
        double c,
        double d,
        double e,
        double f,
        double g,
        double h,
        double i,
        double j)
        : a_(a), b_(b), c_(c), d_(d), e_(e), f_(f), g_(g), h_(h), i_(i), j_(j) {
    }

    /**
     * @brief Constructor quadric from given plane equation: ax+by+cz+d=0.
     * @param a First operand.
     * @param b Second operand.
     * @param c Third operand.
     * @param d Distance or scalar coefficient.
     */
    Quadric(double a = 0.0, double b = 0.0, double c = 0.0, double d = 0.0)
        : a_(a * a),
          b_(a * b),
          c_(a * c),
          d_(a * d),
          e_(b * b),
          f_(b * c),
          g_(b * d),
          h_(c * c),
          i_(c * d),
          j_(d * d) {
    }

    /**
     * @brief Construct from point and normal specifying a plane.
     * @param n Unit normal direction.
     * @param p Point in model coordinates.
     */
    Quadric(const Normal& n, const Point& p) {
        *this = Quadric(n[0], n[1], n[2], -Dot(n, p));
    }

    /**
     * @brief Checks whether the quadric contains no elements.
     * @return True when the active range is empty.
     */
    bool empty() const {
        return 0.0 == a_ && 0.0 == b_ && 0.0 == c_ && 0.0 == d_ && 0.0 == e_ && 0.0 == f_ &&
               0.0 == g_ && 0.0 == h_ && 0.0 == i_ && 0.0 == j_;
    }

    /**
     * @brief Set all matrix entries to zero.
     */
    void clear() {
        a_ = b_ = c_ = d_ = e_ = f_ = g_ = h_ = i_ = j_ = 0.0;
    }

    /**
     * @brief Add given quadric to this quadric.
     * @param q Second quadric.
     * @return Reference to the updated value.
     */
    Quadric& operator+=(const Quadric& q) {
        a_ += q.a_;
        b_ += q.b_;
        c_ += q.c_;
        d_ += q.d_;
        e_ += q.e_;
        f_ += q.f_;
        g_ += q.g_;
        h_ += q.h_;
        i_ += q.i_;
        j_ += q.j_;
        return *this;
    }

    /**
     * @brief Multiply quadric by a scalar.
     * @param s Scalar value.
     * @return Reference to the updated value.
     */
    Quadric& operator*=(double s) {
        a_ *= s;
        b_ *= s;
        c_ *= s;
        d_ *= s;
        e_ *= s;
        f_ *= s;
        g_ *= s;
        h_ *= s;
        i_ *= s;
        j_ *= s;
        return *this;
    }

    /**
     * @brief Assigns the supplied state to this instance.
     * @param q Second quadric.
     * @return Reference to the updated instance.
     */
    Quadric& operator=(const Quadric& q) {
        a_ = q.a_;
        b_ = q.b_;
        c_ = q.c_;
        d_ = q.d_;
        e_ = q.e_;
        f_ = q.f_;
        g_ = q.g_;
        h_ = q.h_;
        i_ = q.i_;
        j_ = q.j_;
        return *this;
    }

    /**
     * @brief Tests the two values for equality.
     * @param q Second quadric.
     * @return True if the compared values are equal.
     */
    bool operator==(const Quadric& q) const {
        return a_ == q.a_ && b_ == q.b_ && c_ == q.c_ && d_ == q.d_ && e_ == q.e_ && f_ == q.f_ &&
               g_ == q.g_ && h_ == q.h_ && i_ == q.i_ && j_ == q.j_;
    }

    /**
     * @brief Tests whether the two values differ.
     * @param q Second quadric.
     * @return True if the compared values differ.
     */
    bool operator!=(const Quadric& q) const {
        return !operator==(q);
    }

    /**
     * @brief Evaluate quadric Q at position p by computing (p^T * Q * p).
     * @param p Point in model coordinates.
     * @return Value produced by the operation.
     */
    double operator()(const Point& p) const {
        const double x(p[0]), y(p[1]), z(p[2]);
        return a_ * x * x + 2.0 * b_ * x * y + 2.0 * c_ * x * z + 2.0 * d_ * x + e_ * y * y +
               2.0 * f_ * y * z + 2.0 * g_ * y + h_ * z * z + 2.0 * i_ * z + j_;
    }

private:

    /**
     * @brief Coefficient a, b, c, d, e, f, g, h, i, j of the symmetric quadric matrix.
     */
    double a_, b_, c_, d_, e_, f_, g_, h_, i_, j_;
};
}

#endif
