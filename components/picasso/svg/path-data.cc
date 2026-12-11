/**
 * @file path-data.cc
 * @brief Absolute path construction from SVG path commands.
 */

#include "path-data.h"

#include "number-list.h"
#include "../geometry/ellipse-arc.h"

#include <cmath>
#include <numbers>

namespace XOS::Picasso::Detail {
namespace {

/**
 * @brief Applies the current origin to a relative point.
 * @param position Parsed point or offset.
 * @param origin Previous point or the absolute origin.
 * @return Absolute coordinates.
 */
Point OffsetPoint(Point position, Point origin) noexcept {
    return {position.x_ + origin.x_, position.y_ + origin.y_};
}

/**
 * @brief Reflects a previous Bézier control point through its endpoint.
 * @param control Last control in the previous curve.
 * @param end Last endpoint and mirror origin.
 * @return New initial control point.
 */
Point ReflectControl(Point control, Point end) noexcept {
    return {2.0 * end.x_ - control.x_, 2.0 * end.y_ - control.y_};
}

}

/**
 * @brief Converts SVG drawing commands into native absolute path commands.
 * @param source Borrowed d attribute text.
 * @return Geometry in the element's user coordinate system.
 */
Path ParseSvgPath(std::string_view source) {
    NumberList reader(source);
    Path       path;
    Point      current;
    Point      start;
    Point      lastControl;
    char       previous = 0;
    char       command  = 0;
    while (!reader.Empty()) {
        if (!reader.HasNumber()) {
            command = reader.ReadCommand();
        }
        const bool  relative = command >= 'a' && command <= 'z';
        const char  kind     = relative ? static_cast<char>(command - 'a' + 'A') : command;
        const Point origin   = relative ? current : Point{};
        if (previous == 0 && kind != 'M') {
            InvalidSvg("SVG path must start with a moveto");
        }
        switch (kind) {
        case 'M':
            current = OffsetPoint(reader.ReadPoint(), origin);
            start   = current;
            path.MoveTo(current);
            command = relative ? 'l' : 'L';
            break;
        case 'L':
            current = OffsetPoint(reader.ReadPoint(), origin);
            path.LineTo(current);
            break;
        case 'H':
            current.x_ = reader.Read() + origin.x_;
            path.LineTo(current);
            break;
        case 'V':
            current.y_ = reader.Read() + origin.y_;
            path.LineTo(current);
            break;
        case 'C': {
            const Point first = OffsetPoint(reader.ReadPoint(), origin);
            lastControl       = OffsetPoint(reader.ReadPoint(), origin);
            current           = OffsetPoint(reader.ReadPoint(), origin);
            path.CubicTo(first, lastControl, current);
            break;
        }
        case 'S': {
            const Point first =
                previous == 'C' || previous == 'S' ? ReflectControl(lastControl, current) : current;
            lastControl = OffsetPoint(reader.ReadPoint(), origin);
            current     = OffsetPoint(reader.ReadPoint(), origin);
            path.CubicTo(first, lastControl, current);
            break;
        }
        case 'Q':
        case 'T': {
            const Point control = kind == 'Q' ? OffsetPoint(reader.ReadPoint(), origin)
                                              : (previous == 'Q' || previous == 'T'
                                                     ? ReflectControl(lastControl, current)
                                                     : current);
            current             = OffsetPoint(reader.ReadPoint(), origin);
            lastControl         = control;
            path.QuadraticTo(control, current);
            break;
        }
        case 'A': {
            const Point  radius   = reader.ReadPoint();
            const double degrees  = std::remainder(reader.Read(), 360.0);
            const bool   largeArc = reader.ReadFlag();
            const bool   sweep    = reader.ReadFlag();
            const Point  end      = OffsetPoint(reader.ReadPoint(), origin);
            AppendEllipseArc(
                path,
                current,
                end,
                {std::abs(radius.x_), std::abs(radius.y_)},
                degrees * (std::numbers::pi_v<double> / 180.0),
                largeArc,
                sweep);
            current = end;
            break;
        }
        case 'Z':
            path.Close();
            current = start;
            command = 0;
            break;
        default: InvalidSvg("SVG path contains an unknown or misplaced command");
        }
        previous = kind;
    }
    return path;
}

}
