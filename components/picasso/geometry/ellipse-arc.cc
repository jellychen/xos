/**
 * @file ellipse-arc.cc
 * @brief Converts endpoint ellipse parameters to a sequence of cubic curves.
 */

#include "ellipse-arc.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::Picasso::Detail {

/**
 * @brief Reconstructs an ellipse from its endpoints and appends its selected sweep.
 * @param path Destination path at start.
 * @param start Arc start.
 * @param end Arc endpoint.
 * @param radius Ellipse radii before endpoint correction.
 * @param rotation Rotation of the ellipse's x axis in radians.
 * @param largeArc Whether the sweep exceeds a half turn.
 * @param clockwise Whether positive angles travel toward the positive y axis.
 */
void AppendEllipseArc(
    Path&  path,
    Point  start,
    Point  end,
    Point  radius,
    double rotation,
    bool   largeArc,
    bool   clockwise) {
    if (start.x_ == end.x_ && start.y_ == end.y_) {
        return;
    }
    if (radius.x_ == 0.0 || radius.y_ == 0.0) {
        path.LineTo(end);
        return;
    }
    constexpr double kPi    = std::numbers::pi_v<double>;
    const double     cosine = std::cos(rotation);
    const double     sine   = std::sin(rotation);
    const double     dx     = (start.x_ - end.x_) * 0.5;
    const double     dy     = (start.y_ - end.y_) * 0.5;

    /*
     * Work in a unit ellipse. When the endpoints are too far apart, enlarge both radii
     * by the same factor so the normalized endpoints span a diameter.
     */
    double x      = (cosine * dx + sine * dy) / radius.x_;
    double y      = (cosine * dy - sine * dx) / radius.y_;
    double length = std::hypot(x, y);
    if (!std::isfinite(length) || length == 0.0) {
        path.LineTo(end);
        return;
    }
    if (length > 1.0) {
        radius.x_ *= length;
        radius.y_ *= length;
        x /= length;
        y /= length;
        length = 1.0;
    }
    const double side        = largeArc == clockwise ? -1.0 : 1.0;
    const double offset      = side * std::sqrt(std::max(0.0, 1.0 - length * length));
    const double centerX     = (y / length) * offset;
    const double centerY     = (-x / length) * offset;
    const Point  startVector = {x - centerX, y - centerY};
    const Point  endVector   = {-x - centerX, -y - centerY};
    double       angle       = std::atan2(startVector.y_, startVector.x_);
    double       sweep       = std::atan2(
        startVector.x_ * endVector.y_ - startVector.y_ * endVector.x_,
        startVector.x_ * endVector.x_ + startVector.y_ * endVector.y_);
    if (clockwise && sweep < 0.0) {
        sweep += 2.0 * kPi;
    } else if (!clockwise && sweep > 0.0) {
        sweep -= 2.0 * kPi;
    }

    /*
     * Short segments bound geometric error. Express every point relative to the
     * original start vector so a small arc on a large ellipse avoids center cancellation.
     */
    const int    count   = std::max(1, static_cast<int>(std::ceil(std::abs(sweep) / (kPi / 4.0))));
    const double step    = sweep / count;
    const double tangent = (4.0 / 3.0) * std::tan(step / 4.0);
    const auto   map     = [&](double u, double v) -> Point {
        const double localX = (u - startVector.x_) * radius.x_;
        const double localY = (v - startVector.y_) * radius.y_;
        return {
            start.x_ + cosine * localX - sine * localY,
            start.y_ + sine * localX + cosine * localY,
        };
    };
    for (int index = 0; index < count; ++index) {
        const double next    = angle + step;
        const double sinFrom = std::sin(angle);
        const double cosFrom = std::cos(angle);
        const double sinTo   = std::sin(next);
        const double cosTo   = std::cos(next);
        path.CubicTo(
            map(cosFrom - tangent * sinFrom, sinFrom + tangent * cosFrom),
            map(cosTo + tangent * sinTo, sinTo - tangent * cosTo),
            index + 1 == count ? end : map(cosTo, sinTo));
        angle = next;
    }
}

}
