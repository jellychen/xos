/**
 * @file ray-projection.cc
 * @brief Record dominant-axis triangle intersections and their ray derivatives.
 */

#include "ray-projection.h"

#include "../ir/kernel.h"
#include "float64.h"
#include "index.h"
#include "linear.h"

namespace XOS::Parallix::Detail {
namespace {

/**
 * @brief Retain original dominant depths for the direction derivative.
 */
struct Projection {
    /**
     * @brief Sheared corners with unscaled dominant depth, in face order.
     */
    Vector3 a_, b_, c_;

    /**
     * @brief Projected edge functions, their sum and ray numerator.
     */
    Value u_, v_, w_, det_, time_;
};

/**
 * @brief Rotate a vector into the major-axis frame and orient its transverse axes.
 * @param frame Direction-dependent permutation.
 * @param value Vector in mesh coordinates.
 * @return Two transverse components and the dominant component.
 * @throws std::logic_error For incompatible nodes or recording scope.
 */
Vector3 Rotate(const RayProjection& frame, const Vector3& value) {
    const auto choose = [&](Value x, Value y, Value z) {
        return Select(frame.axis_ < UInt(1), x, Select(frame.axis_ < UInt(2), y, z));
    };
    const auto x = choose(value.y_, value.z_, value.x_);
    const auto y = choose(value.z_, value.x_, value.y_);
    return {
        Select(frame.reverse_, y, x),
        Select(frame.reverse_, x, y),
        choose(value.x_, value.y_, value.z_)};
}

/**
 * @brief Restore mesh-axis order after differentiation in the ray frame.
 * @param frame Direction-dependent permutation.
 * @param value Derivatives in transverse and depth order.
 * @return Contributions for the original vector.
 * @throws std::logic_error For incompatible nodes or recording scope.
 */
Vector3 Restore(const RayProjection& frame, const Vector3& value) {
    const auto x      = Select(frame.reverse_, value.y_, value.x_);
    const auto y      = Select(frame.reverse_, value.x_, value.y_);
    const auto choose = [&](Value a, Value b, Value c) {
        return Select(frame.axis_ < UInt(1), a, Select(frame.axis_ < UInt(2), b, c));
    };
    return {choose(value.z_, y, x), choose(x, value.z_, y), choose(y, x, value.z_)};
}

/**
 * @brief Evaluate a projected edge in the arithmetic order of the selected sweep.
 * @param a First projected vertex.
 * @param b Second projected vertex.
 * @param reverse Warp recomputes the reverse determinant with ordinary products.
 * @return Signed two-dimensional determinant.
 * @throws std::logic_error For incompatible nodes or recording scope.
 */
Value Edge(const Vector3& a, const Vector3& b, bool reverse) {
    const auto rounded = a.y_ * b.x_;
    if (reverse) {
        return a.x_ * b.y_ - rounded;
    }
    const auto main  = Fma(a.x_, b.y_, NativeNegate(rounded));
    const auto error = Fma(NativeNegate(a.y_), b.x_, rounded);
    return main + error;
}

/**
 * @brief Project and shear a triangle, resolving exactly zero edges at higher precision.
 * @param frame Shared direction-dependent frame.
 * @param start Ray origin.
 * @param vertices Mesh-space corners.
 * @param reverse Use the arithmetic order of the reverse ray kernel.
 * @return Edge weights and distance numerator before normalization.
 * @throws std::logic_error For incompatible nodes or recording scope.
 */
Projection Project(
    const RayProjection&          frame,
    const Vector3&                start,
    const std::array<Vector3, 3>& vertices,
    bool                          reverse) {
    const auto shear = [&](const Vector3& corner) {
        const auto r = Rotate(frame, corner - start);
        return Vector3{r.x_ - frame.scale_.x_ * r.z_, r.y_ - frame.scale_.y_ * r.z_, r.z_};
    };
    const auto a = shear(vertices[0]), b = shear(vertices[1]), c = shear(vertices[2]);
    const auto first = Local(Edge(c, b, reverse)), second = Local(Edge(a, c, reverse)),
               third = Local(Edge(b, a, reverse));

    /*
     * A shared edge needs one consistent classification. Keep the wide
     * arithmetic inside the rare branch so interior rays use only f32.
     */
    If(Min(Abs(first.Get()), Min(Abs(second.Get()), Abs(third.Get()))) <= 0.0f, [&] {
        const auto wide = [](const Vector3& p, const Vector3& q) {
            return Float(Float64(p.x_) * Float64(q.y_) - Float64(p.y_) * Float64(q.x_));
        };
        first.Set(wide(c, b));
        second.Set(wide(a, c));
        third.Set(wide(b, a));
    });
    const auto u = first.Get(), v = second.Get(), w = third.Get(), s = frame.scale_.z_;
    const auto time = u * (s * a.z_) + v * (s * b.z_) + w * (s * c.z_);
    return {a, b, c, u, v, w, u + v + w, time};
}

/**
 * @brief Accept closed edges in either winding and enforce forward travel.
 * @param p Sheared triangle and unnormalized hit parameters.
 * @return True for a forward hit with nonzero determinant.
 * @throws std::logic_error For incompatible nodes or recording scope.
 */
Value Accept(const Projection& p) {
    const auto lo      = Min(p.u_, Min(p.v_, p.w_));
    const auto hi      = Max(p.u_, Max(p.v_, p.w_));
    const auto aligned = Select(p.det_ < 0.0f, NativeNegate(hi), lo);
    const auto depth   = Select(p.det_ < 0.0f, NativeNegate(p.time_), p.time_);
    return 0.0f <= Select(0.0f < Abs(p.det_), Min(aligned, depth), Constant(-1));
}

/**
 * @brief Differentiate the three quotients with respect to a single ray coordinate.
 * @param frame Shared direction and shear factors.
 * @param p Projected face selected in the forward sweep.
 * @param seed Weights for distance and both barycentric coordinates.
 * @param origin True for an origin component, false for a direction component.
 * @param axis Transverse x or y, or dominant depth.
 * @param reciprocal Guarded reciprocal of the signed determinant.
 * @return Weighted derivative for one component in projection order.
 * @throws std::logic_error For incompatible nodes or recording scope.
 */
Value Partial(
    const RayProjection& frame,
    const Projection&    p,
    Value                seed,
    bool                 origin,
    unsigned             axis,
    Value                reciprocal) {
    /*
     * A change of origin translates all projected corners equally.
     * A direction change also depends on the individual corner depths.
     */
    const auto zero = Constant(0), minus = Constant(-1);
    const auto s = frame.scale_, d = frame.direction_;
    const auto delta = [&](const Vector3& corner) -> Vector3 {
        const auto lateral = origin ? minus : NativeNegate(s.z_) * corner.z_;
        if (axis == 0) {
            return {lateral, zero, zero};
        }
        if (axis == 1) {
            return {zero, lateral, zero};
        }
        if (origin) {
            return {s.x_, s.y_, NativeNegate(s.z_)};
        }
        return {
            d.x_ * s.z_ * s.z_ * corner.z_,
            d.y_ * s.z_ * s.z_ * corner.z_,
            NativeNegate(s.z_) * s.z_ * corner.z_};
    };
    const auto da = delta(p.a_), db = delta(p.b_), dc = delta(p.c_);
    const auto edge = [](const Vector3& x, const Vector3& y, const Vector3& dx, const Vector3& dy) {
        return x.x_ * dy.y_ + y.y_ * dx.x_ - x.y_ * dy.x_ - y.x_ * dx.y_;
    };
    const auto du = edge(p.c_, p.b_, dc, db), dv = edge(p.a_, p.c_, da, dc),
               dw = edge(p.b_, p.a_, db, da);
    const auto dt = du * (s.z_ * p.a_.z_) + p.u_ * da.z_ + dv * (s.z_ * p.b_.z_) + p.v_ * db.z_ +
                    dw * (s.z_ * p.c_.z_) + p.w_ * dc.z_;
    const auto sum = du + dv + dw, square = reciprocal * reciprocal;
    const auto quotient = [&](Value numerator, Value slope) {
        return reciprocal * slope + NativeNegate(numerator) * square * sum;
    };
    return seed[1] * quotient(p.u_, du) + seed[2] * quotient(p.v_, dv) +
           seed[0] * quotient(p.time_, dt);
}

}  // namespace

/**
 * @brief Choose the first maximum magnitude axis and cache direction ratios once per ray.
 * @param direction Non-normalized mesh-space ray direction.
 * @return A projection reusable across all leaf candidates.
 * @throws std::logic_error For incompatible nodes or recording scope.
 */
RayProjection ProjectRay(const Vector3& direction) {
    const auto x = Abs(direction.x_), y = Abs(direction.y_), z = Abs(direction.z_);
    const auto axis = Select(Max(x, y) < z, UInt(2), Select(x < y, UInt(1), UInt(0)));
    const auto major =
        Select(axis < UInt(1), direction.x_, Select(axis < UInt(2), direction.y_, direction.z_));
    RayProjection frame{axis, major < 0.0f, {}, {}};
    frame.direction_ = Rotate(frame, direction);

    /*
     * A zero direction has no transverse projection. The caller rejects
     * it even when all three coordinates lie inside the bounding box.
     */
    const auto safe = Select(0.0f < Abs(major), major, Constant(1));
    frame.scale_    = {frame.direction_.x_ / safe, frame.direction_.y_ / safe, Constant(1) / safe};
    return frame;
}

/**
 * @brief Invoke a mesh query visitor for a forward intersection.
 * @param frame Precomputed ray permutation and shear factors.
 * @param start Ray origin in mesh space.
 * @param vertices Winding-ordered triangle positions.
 * @param visit Receives distance, first and second vertex weights, and signed determinant.
 * @throws std::logic_error For incompatible nodes or recording scope.
 */
void IntersectFace(
    const RayProjection&                                   frame,
    const Vector3&                                         start,
    const std::array<Vector3, 3>&                          vertices,
    const std::function<void(Value, Value, Value, Value)>& visit) {
    const auto p = Project(frame, start, vertices, false);
    If(Accept(p), [&] {
        const auto inv = Constant(1) / p.det_;
        visit(p.time_ * inv, p.u_ * inv, p.v_ * inv, p.det_);
    });
}

/**
 * @brief Pull back distance and barycentric seeds through the selected triangle only.
 * @param start Original ray origin.
 * @param direction Original non-normalized direction.
 * @param vertices Load the winning face inside the successful branch only.
 * @param hit Successful forward result, including clipping.
 * @param seed Packed result cotangents, beginning with distance and two vertex weights.
 * @return Origin and direction contributions in mesh coordinates.
 * @throws std::logic_error For incompatible nodes or recording scope.
 */
std::vector<Value> RayDerivatives(
    const Vector3&                                 start,
    const Vector3&                                 direction,
    const std::function<std::array<Vector3, 3>()>& vertices,
    Value                                          hit,
    Value                                          seed) {
    /*
     * An absent triangle would have three zero edge functions and take
     * the binary64 edge path on every miss. Skip both the vertex loads
     * and the derivative arithmetic when the forward traversal was clipped.
     */
    const auto       zero = Constant(0);
    const std::array slopes{
        Local(zero), Local(zero), Local(zero), Local(zero), Local(zero), Local(zero)};
    If(hit, [&] {
        const auto frame = ProjectRay(direction);
        const auto p     = Project(frame, start, vertices(), true);

        /*
         * Warp's reverse edge test uses separately rounded products,
         * so even a forward hit can lie outside the reverse triangle.
         */
        If(Accept(p), [&] {
            const auto inv = Constant(1) / p.det_;
            for (unsigned group = 0; group < 2; ++group) {
                const auto at = [&](unsigned axis) {
                    return zero + Partial(frame, p, seed, group == 0, axis, inv);
                };
                const auto v = Restore(frame, {at(0), at(1), at(2)});
                slopes[3 * group].Set(v.x_);
                slopes[3 * group + 1].Set(v.y_);
                slopes[3 * group + 2].Set(v.z_);
            }
        });
    });
    return {
        Vec({slopes[0].Get(), slopes[1].Get(), slopes[2].Get()}),
        Vec({slopes[3].Get(), slopes[4].Get(), slopes[5].Get()})};
}

}  // namespace XOS::Parallix::Detail
