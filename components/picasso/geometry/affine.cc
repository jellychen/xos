/**
 * @file affine.cc
 * @brief Evaluation and composition of 2D affine maps.
 */

#include "affine.h"

#include <cmath>

namespace XOS::Picasso {

/**
 * @brief Applies the linear terms and origin shift.
 * @param point Source point.
 * @return Mapped point.
 */
Point Affine::Map(Point point) const noexcept {
    return {xx_ * point.x_ + xy_ * point.y_ + tx_, yx_ * point.x_ + yy_ * point.y_ + ty_};
}

/**
 * @brief Composes the current basis and origin with another map.
 * @param next Transformation applied last.
 * @return Combined transform.
 */
Affine Affine::FollowedBy(const Affine& next) const noexcept {
    const Point origin = next.Map({tx_, ty_});
    return {
        next.xx_ * xx_ + next.xy_ * yx_,
        next.yx_ * xx_ + next.yy_ * yx_,
        next.xx_ * xy_ + next.xy_ * yy_,
        next.yx_ * xy_ + next.yy_ * yy_,
        origin.x_,
        origin.y_,
    };
}

/**
 * @brief Detects an exact identity without mapping points.
 * @return Whether the basis and origin are unchanged.
 */
bool Affine::IsIdentity() const noexcept {
    return xx_ == 1.0 && yx_ == 0.0 && xy_ == 0.0 && yy_ == 1.0 && tx_ == 0.0 && ty_ == 0.0;
}

/**
 * @brief Finds the inverse basis and moves back by the transformed origin.
 * @return The finite inverse or no value for an unusable mapping.
 */
std::optional<Affine> Affine::Inverse() const noexcept {
    const double determinant = xx_ * yy_ - xy_ * yx_;
    if (determinant == 0.0 || !std::isfinite(determinant)) {
        return std::nullopt;
    }
    Affine inverse{yy_ / determinant, -yx_ / determinant, -xy_ / determinant, xx_ / determinant};
    const Point origin = inverse.Map({-tx_, -ty_});
    if (!std::isfinite(inverse.xx_) || !std::isfinite(inverse.xy_) || !std::isfinite(inverse.yx_) ||
        !std::isfinite(inverse.yy_) || !std::isfinite(origin.x_) || !std::isfinite(origin.y_)) {
        return std::nullopt;
    }
    inverse.tx_ = origin.x_;
    inverse.ty_ = origin.y_;
    return inverse;
}

/**
 * @brief Replays absolute path verbs with transformed coordinates.
 * @param path Geometry to map.
 * @param matrix Source-to-destination transformation.
 * @return Equivalent geometry in destination coordinates.
 */
Path TransformPath(const Path& path, const Affine& matrix) {
    Path result;
    result.SetFillRule(path.ResolveFillRule());
    for (const auto& command : path.Commands()) {
        const auto& points = command.points_;
        switch (command.verb_) {
        case PathVerb::MOVE: result.MoveTo(matrix.Map(points[0])); break;
        case PathVerb::LINE: result.LineTo(matrix.Map(points[0])); break;
        case PathVerb::QUADRATIC:
            result.QuadraticTo(matrix.Map(points[0]), matrix.Map(points[1]));
            break;
        case PathVerb::CUBIC:
            result.CubicTo(matrix.Map(points[0]), matrix.Map(points[1]), matrix.Map(points[2]));
            break;
        case PathVerb::CLOSE: result.Close(); break;
        }
    }
    return result;
}

}
