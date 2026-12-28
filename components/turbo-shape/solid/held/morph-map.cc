/**
 * @file morph-map.cc
 * @brief Maps signed offsets through bounded reference charts.
 * @details C++20 adaptation of SolidCore SurfaceToSurfaceMap. See solid/NOTICE.
 */

#include "morph-map.h"

#include "solid/curve/rim-interval.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/query/body-query.h"

namespace XOS::TS::Solid::Detail {
namespace {
using Point    = glm::dvec3;
using UV       = glm::dvec2;
using Interval = RimInterval;

/**
 * @brief Reads the trim rectangle and outward orientation in the view's numbering.
 * @param view Borrowed solid or sheet.
 * @param id Local face.
 * @return The native reference with finite, nondegenerate parameter intervals.
 */
std::optional<MorphFace> Reference(SheetView view, std::size_t id) {
    const auto face = view.Face(id);
    if (!face) {
        return {};
    }
    const auto&     source = view.Source().Native();
    const BodyQuery query(source);
    const auto      bounds = query.UVBounds(face->first);
    if (!bounds) {
        return {};
    }
    const auto [u, v] = *bounds;
    const UV width{u.y - u.x, v.y - v.x};
    if (!(width.x > 1.e-12 && width.y > 1.e-12 && std::isfinite(width.x + width.y))) {
        return {};
    }
    const auto& g        = source.Shell().geometry_;
    const bool  reversed = face->second != bool(g && g->reversed_[face->first]);
    return MorphFace{
        query.FaceSurface(face->first), {u.x, v.x},
         width, reversed
    };
}

/**
 * @brief Normalizes a direction without overflowing or losing tiny inputs.
 * @param d Nonzero vector to normalize in place.
 * @return Whether its direction is finite.
 */
bool Normalize(Point& d) {
    const auto size = std::max({std::abs(d.x), std::abs(d.y), std::abs(d.z)});
    if (!Finite(d) || size == 0.) {
        return false;
    }
    d /= size;
    d /= glm::length(d);
    return true;
}

/**
 * @brief Computes the normalized base projection before clamping.
 * @param map Prepared map.
 * @param p Point on the original solid.
 * @return Unbounded normalized UV coordinates.
 */
UV Raw(const MorphMap& map, Point p) {
    const auto d = p - std::get<PlaneForm>(*map.base_.surface_.Form()).origin_;
    return (UV(glm::dot(d, map.grad_u_), glm::dot(d, map.grad_v_)) - map.base_.min_) /
           map.base_.span_;
}

/**
 * @brief Applies the normalized parameter permutation to a position or tangent.
 * @param m Projection options.
 * @param uv Normalized position or displacement.
 * @param unit One for positions, zero for displacements.
 * @return Oriented coordinates.
 */
UV Orient(const HeldMorph& m, UV uv, double unit) {
    if (m.swap_uv_) {
        std::swap(uv.x, uv.y);
    }
    if (m.flip_u_) {
        uv.x = unit - uv.x;
    }
    if (m.flip_v_) {
        uv.y = unit - uv.y;
    }
    return uv;
}

/**
 * @brief Bounds derivatives of a tensor Bezier polynomial on its entire normalized domain.
 * @param map Destination for curvature and normal bounds.
 * @param net Single-span control net.
 * @return True when the control derivatives and outward normal can be enclosed.
 */
bool BoundControl(MorphMap& map, const Tensor& net) {
    const auto u = net.basis_[0].Degree(), v = net.basis_[1].Degree();
    if (!u || !v || u > 5 || v > 5 || net.basis_[0].Count() != u + 1 ||
        net.basis_[1].Count() != v + 1) {
        return false;
    }
    for (unsigned axis = 0; axis < 2; ++axis) {
        const auto& basis = net.basis_[axis];
        const auto  range = basis.Range();
        if (!basis.IsClamped() || map.control_.min_[axis] < range.x ||
            map.control_.span_[axis] > range.y - map.control_.min_[axis]) {
            return false;
        }
    }
    const auto                           n = u + 1;
    std::array<std::array<Point, 36>, 2> tangent{};
    std::array<unsigned, 2>              counts{};
    std::array<double, 4>                bounds{};
    for (unsigned a = 0; a <= std::min(3u, u); ++a) {
        for (unsigned b = 0; b <= std::min(3 - a, v); ++b) {
            if (!a && !b) {
                continue;
            }
            std::array<Point, 36> p;
            for (unsigned i = 0; i < net.controls_.size(); ++i) {
                if (net.controls_[i].w != 1.) {
                    return false;
                }
                p[i] = Point(net.controls_[i]);
            }
            unsigned w = u, h = v;
            for (unsigned r = 0; r < a + b; ++r) {
                const auto stride = r < a ? 1u : n;
                const auto factor = double(r < a ? w-- : h--);
                for (unsigned j = 0; j <= h; ++j) {
                    for (unsigned i = 0; i <= w; ++i) {
                        const auto k = i + n * j;
                        p[k]         = (p[k + stride] - p[k]) * factor;
                    }
                }
            }
            for (unsigned j = 0; j <= h; ++j) {
                for (unsigned i = 0; i <= w; ++i) {
                    const auto d = p[i + n * j];
                    if (a + b == 1) {
                        tangent[b][counts[b]++] = d;
                    }
                    bounds[a + b] = std::max(bounds[a + b], glm::length(d));
                }
            }
        }
    }
    map.surface_second_ = bounds[2];
    if (map.options_.translate_) {
        return std::isfinite(bounds[2]);
    }

    // The cross product is a convex combination of all U/V derivative pole pairs.
    // A positive common projection supplies a lower bound on its length.
    auto axis = glm::cross(tangent[0][0], tangent[1][0]);
    if (!Normalize(axis)) {
        return false;
    }
    double low = std::numeric_limits<double>::infinity();
    for (unsigned i = 0; i < counts[0]; ++i) {
        for (unsigned j = 0; j < counts[1]; ++j) {
            low = std::min(low, glm::dot(axis, glm::cross(tangent[0][i], tangent[1][j])));
        }
    }
    low -= 1.e-12 * bounds[1] * bounds[1];
    if (!(low > 0.)) {
        return false;
    }
    const double d     = 2. * bounds[1] * bounds[2] / low;
    map.normal_first_  = d;
    map.normal_second_ = 2. * (bounds[1] * bounds[3] + bounds[2] * bounds[2]) / low + 3. * d * d;
    return std::isfinite(map.normal_second_);
}

/**
 * @brief Outward-rounded dot product used to reject singular projection systems.
 * @param a First vector.
 * @param b Second vector.
 * @return A closed interval containing the product.
 */
Interval Dot(Point a, Point b) {
    return Interval::At(a.x) * Interval::At(b.x) + Interval::At(a.y) * Interval::At(b.y) +
           Interval::At(a.z) * Interval::At(b.z);
}
}

/**
 * @brief Prepares the original two-equation projection in the requested direction frame.
 * @param base Base reference selection.
 * @param from Local projection face.
 * @param control Destination reference selection.
 * @param to Local destination face.
 * @param options Borrowed settings.
 * @return A prepared map or no value for invalid reference data.
 */
std::optional<MorphMap> MorphMap::Create(
    SheetView        base,
    std::size_t      from,
    SheetView        control,
    std::size_t      to,
    const HeldMorph& options) {
    if (!(std::isfinite(options.scale_) && options.tolerance_ > 0. &&
          std::isfinite(options.tolerance_))) {
        return {};
    }
    auto a = Reference(base, from), b = Reference(control, to);
    if (!a || !b) {
        return {};
    }
    MorphMap map{options, std::move(*a), std::move(*b), {}, {}, {}};
    if (options.along_) {
        map.direction_ = *options.along_;
        if (!Normalize(map.direction_)) {
            return {};
        }
    }
    if (options.scale_ == 0.) {
        return map;
    }
    const auto* plane = std::get_if<PlaneForm>(map.base_.surface_.Form());
    if (!plane) {
        return {};
    }
    auto first = plane->du_, second = plane->dv_;
    if (options.along_) {
        const auto d = map.direction_;
        first        = glm::normalize(
            glm::cross(d, std::abs(d.x) < .9 ? Point(1., 0., 0.) : Point(0., 1., 0.)));
        second = glm::cross(d, first);
    } else {
        map.direction_ = glm::cross(first, second);
        if (!Normalize(map.direction_)) {
            return {};
        }
        if (map.base_.reversed_) {
            map.direction_ = -map.direction_;
        }
    }
    const auto aa = Dot(plane->du_, first), ab = Dot(plane->dv_, first),
               ba = Dot(plane->du_, second), bb = Dot(plane->dv_, second);
    const auto det = aa * bb - ab * ba;
    if (!det.Valid() || (det.lo_ <= 0. && det.hi_ >= 0.)) {
        return {};
    }
    const auto inv = 1. / (glm::dot(plane->du_, first) * glm::dot(plane->dv_, second) -
                           glm::dot(plane->dv_, first) * glm::dot(plane->du_, second));
    map.grad_u_ =
        first * (glm::dot(plane->dv_, second) * inv) - second * (glm::dot(plane->dv_, first) * inv);
    map.grad_v_ =
        second * (glm::dot(plane->du_, first) * inv) - first * (glm::dot(plane->du_, second) * inv);
    if (!Finite(map.grad_u_) || !Finite(map.grad_v_)) {
        return {};
    }
    const auto& surface = map.control_.surface_;
    const auto* tensor  = surface.ControlNet();
    if (tensor ? !BoundControl(map, *tensor) : !std::get_if<PlaneForm>(surface.Form())) {
        return {};
    }
    return map;
}

/**
 * @brief Evaluates one transfer and applies the residual in the unmodified world frame.
 * @param source Planar chart.
 * @param parameter Native UV coordinates.
 * @return Mapped position and first partials, absent on a miss or a singular normal.
 */
std::optional<SurfaceJet> MorphMap::Jet(const MorphRegion& source, UV parameter) const {
    const auto& f      = source.frame_;
    const auto  p      = f.origin_ + parameter.x * f.du_ + parameter.y * f.dv_;
    const auto  raw    = Raw(*this, p);
    const auto  uv     = glm::clamp(raw, 0., 1.);
    const auto  base   = base_.min_ + uv * base_.span_;
    const auto  target = control_.min_ + Orient(options_, uv, 1.) * control_.span_;
    const auto  foot   = base_.surface_.Point(base.x, base.y);
    const auto  jet    = control_.surface_.Jet(target.x, target.y, options_.translate_ ? 1 : 2);
    if (!foot || !jet) {
        return {};
    }
    const auto offset   = p - *foot;
    const auto h        = glm::dot(offset, direction_);
    const auto residual = offset - direction_ * h;
    if (options_.along_ && !(glm::length(residual) <= options_.tolerance_)) {
        return {};
    }
    const auto normal = options_.translate_ ? std::nullopt : jet->Normal();
    if (!options_.translate_ && !normal) {
        return {};
    }
    const double side = control_.reversed_ ? -1. : 1.;
    const auto   point =
        options_.translate_ ? jet->point_ + offset : jet->point_ + side * (*normal) * h + residual;
    const auto& plane      = std::get<PlaneForm>(*base_.surface_.Form());
    const auto  derivative = [&](Point dp) {
        UV ds{glm::dot(dp, grad_u_), glm::dot(dp, grad_v_)};
        for (unsigned i = 0; i < 2; ++i) {
            if (raw[i] < 0. || raw[i] > 1.) {
                ds[i] = 0.;
            }
        }
        const auto dt    = Orient(options_, ds / base_.span_, 0.) * control_.span_;
        const auto delta = dp - plane.du_ * ds.x - plane.dv_ * ds.y;
        auto       value = jet->du_ * dt.x + jet->dv_ * dt.y + delta;
        if (!options_.translate_) {
            const auto du    = jet->duu_ * dt.x + jet->duv_ * dt.y,
                       dv    = jet->duv_ * dt.x + jet->dvv_ * dt.y;
            const auto cross = glm::cross(du, jet->dv_) + glm::cross(jet->du_, dv);
            const auto dn    = (cross - *normal * glm::dot(*normal, cross)) /
                            glm::length(glm::cross(jet->du_, jet->dv_));
            value += (side * (*normal) - direction_) * glm::dot(delta, direction_) + side * dn * h;
        }
        return dp + options_.scale_ * (value - dp);
    };
    SurfaceJet out{p + options_.scale_ * (point - p), derivative(f.du_), derivative(f.dv_)};
    if (!Finite(out.point_) || !Finite(out.du_) || !Finite(out.dv_)) {
        return {};
    }
    return out;
}

/**
 * @brief Evaluates a single point through the same surface correspondence.
 * @param p Original position.
 * @return Mapped position or no value on a miss.
 */
std::optional<Point> MorphMap::At(Point p) const {
    const auto mapped = Jet(
        {
            {p, {}, {}},
            {},
            {}
    },
        {});
    return mapped ? std::optional<Point>(mapped->point_) : std::nullopt;
}

/**
 * @brief Bounds the Hessian along both directions of a source rectangle or segment.
 * @param source Source patch in physical coordinates.
 * @return UU, UV, VV norm bounds on a single affine projection regime.
 */
std::optional<Point> MorphMap::Curvature(const MorphRegion& source) const {
    const auto& f = source.frame_;
    UV low(std::numeric_limits<double>::infinity()), high(-std::numeric_limits<double>::infinity());
    double height = 0.;
    for (double u : {source.low_.x, source.high_.x}) {
        for (double v : {source.low_.y, source.high_.y}) {
            const auto p    = f.origin_ + u * f.du_ + v * f.dv_;
            const auto r    = Raw(*this, p);
            low             = glm::min(low, r);
            high            = glm::max(high, r);
            const auto uv   = base_.min_ + base_.span_ * glm::clamp(r, 0., 1.);
            const auto foot = base_.surface_.Point(uv.x, uv.y);
            if (!foot || !At(p)) {
                return {};
            }
            height = std::max(height, std::abs(glm::dot(p - *foot, direction_)));
        }
    }
    UV          q{}, dh{};
    const auto& plane = std::get<PlaneForm>(*base_.surface_.Form());
    // Identical planar coordinate frames cancel the clamped foot exactly. The resulting
    // translation has zero Hessian even for intervals crossing a trim boundary.
    const auto* destination = std::get_if<PlaneForm>(control_.surface_.Form());
    if (destination && !options_.along_ && !options_.swap_uv_ && !options_.flip_u_ &&
        !options_.flip_v_ && base_.span_ == control_.span_ && plane.du_ == destination->du_ &&
        plane.dv_ == destination->dv_ &&
        (options_.translate_ || base_.reversed_ == control_.reversed_)) {
        return Point{};
    }
    for (unsigned i = 0; i < 2; ++i) {
        const auto dp = i ? f.dv_ : f.du_;
        UV         grad{glm::dot(dp, grad_u_), glm::dot(dp, grad_v_)};
        for (unsigned j = 0; j < 2; ++j) {
            if (high[j] <= 0. || low[j] >= 1.) {
                grad[j] = 0.;
            } else if (low[j] < 0. || high[j] > 1.) {
                return {};
            }
        }
        q[i]  = std::abs(grad.x / base_.span_.x) + std::abs(grad.y / base_.span_.y);
        dh[i] = std::abs(glm::dot(dp - plane.du_ * grad.x - plane.dv_ * grad.y, direction_));
    }
    const auto bound = [&](int a, int b) {
        return std::abs(options_.scale_) *
               ((surface_second_ + height * normal_second_) * q[a] * q[b] +
                normal_first_ * (q[a] * dh[b] + q[b] * dh[a]));
    };
    return Point{bound(0, 0), bound(0, 1), bound(1, 1)};
}

/**
 * @brief Matches the exact rigid path before any sampled fit.
 * @param target Input geometry whose box must project without clamping.
 * @return Proper translation or rotation in the local column-vector convention.
 */
std::optional<glm::dmat4> MorphMap::Rigid(const Body& target) const {
    const auto* b = std::get_if<PlaneForm>(base_.surface_.Form());
    const auto* c = std::get_if<PlaneForm>(control_.surface_.Form());
    if (!b || !c) {
        return {};
    }
    const auto same = base_.min_ == control_.min_ && base_.span_ == control_.span_ &&
                      b->origin_ == c->origin_ && b->du_ == c->du_ && b->dv_ == c->dv_ &&
                      base_.reversed_ == control_.reversed_ && !options_.flip_u_ &&
                      !options_.flip_v_ && !options_.swap_uv_;
    if (same && !options_.along_) {
        return glm::dmat4(1.);
    }
    const auto bounds = target.Bounds();
    if (!bounds) {
        return {};
    }
    for (unsigned bits = 0; bits < 8; ++bits) {
        Point p;
        for (unsigned i = 0; i < 3; ++i) {
            p[i] = bits & (1u << i) ? bounds->first[i] : bounds->second[i];
        }
        const auto uv = Raw(*this, p);
        if (!(uv.x > 0. && uv.x < 1. && uv.y > 0. && uv.y < 1.)) {
            return {};
        }
    }
    const auto sample = [&](UV uv) {
        const auto t = control_.min_ + control_.span_ * Orient(options_, uv, 1.);
        return c->origin_ + t.x * c->du_ + t.y * c->dv_;
    };
    const auto b0 = b->origin_ + base_.min_.x * b->du_ + base_.min_.y * b->dv_,
               c0 = sample({0., 0.});
    const auto bu = b->du_ * base_.span_.x, bv = b->dv_ * base_.span_.y;
    const auto cu = sample({1., 0.}) - c0, cv = sample({0., 1.}) - c0;
    const auto nc   = glm::normalize(glm::cross(c->du_, c->dv_)) * (control_.reversed_ ? -1. : 1.);
    const auto span = 1. + glm::length(bu) + glm::length(bv), tol = span * 1.e-13;
    glm::dmat4 matrix(1.);
    if (glm::length(cu - bu) <= tol && glm::length(cv - bv) <= tol &&
        (options_.translate_ || glm::length(nc - direction_) <= 1.e-13)) {
        matrix[3] = glm::dvec4((c0 - b0) * options_.scale_, 1.);
        return matrix;
    }
    if (options_.along_ || options_.translate_ || std::abs(options_.scale_ - 1.) > 1.e-15 ||
        std::abs(glm::length(cu) - glm::length(bu)) > tol ||
        std::abs(glm::length(cv) - glm::length(bv)) > tol ||
        std::abs(glm::dot(cu, cv) - glm::dot(bu, bv)) > tol * span) {
        return {};
    }
    const auto u = glm::normalize(bu), v = glm::cross(direction_, u);
    const auto x = glm::normalize(cu), y = glm::cross(nc, x);
    if (std::abs(glm::dot(bv, v) - glm::dot(cv, y)) > tol) {
        return {};
    }
    for (unsigned i = 0; i < 3; ++i) {
        matrix[i] = glm::dvec4(x * u[i] + y * v[i] + nc * direction_[i], 0.);
    }
    matrix[3] = glm::dvec4(c0 - glm::dmat3(matrix) * b0, 1.);
    return matrix;
}

}
