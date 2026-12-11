/**
 * @file shapes.cc
 * @brief Native geometry for the basic SVG shape elements.
 */

#include "shapes.h"

#include "coordinates.h"
#include "number-list.h"
#include "path-data.h"
#include "../geometry/ellipse-arc.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::Picasso::Detail {
namespace {

/**
 * @brief Appends an axis-aligned ellipse using four exact endpoints.
 * @param path Destination geometry.
 * @param center Ellipse center in user units.
 * @param radius Positive axis radii in user units.
 */
void AddEllipse(Path& path, Point center, Point radius) {
    const Point edge[] = {
        {center.x_ + radius.x_,             center.y_},
        {            center.x_, center.y_ + radius.y_},
        {center.x_ - radius.x_,             center.y_},
        {            center.x_, center.y_ - radius.y_},
        {center.x_ + radius.x_,             center.y_},
    };
    path.MoveTo(edge[0]);
    for (int i = 0; i < 4; ++i) {
        AppendEllipseArc(path, edge[i], edge[i + 1], radius, 0.0, false, true);
    }
    path.Close();
}

/**
 * @brief Builds a clockwise rounded rectangle, clamping each radius to its half extent.
 * @param path Destination geometry.
 * @param origin Upper-left corner.
 * @param size Positive width and height.
 * @param radius Nonnegative x and y corner radii.
 */
void AddRoundedRect(Path& path, Point origin, Point size, Point radius) {
    if (radius.x_ == 0.0 || radius.y_ == 0.0) {
        path.AddRectangle(origin, size.x_, size.y_);
        return;
    }
    radius.x_              = std::min(radius.x_, size.x_ * 0.5);
    radius.y_              = std::min(radius.y_, size.y_ * 0.5);
    const double x1        = origin.x_;
    const double y1        = origin.y_;
    const double x2        = origin.x_ + size.x_;
    const double y2        = origin.y_ + size.y_;
    const Point  corners[] = {
        {x2 - radius.x_,             y1},
        {            x2, y1 + radius.y_},
        {            x2, y2 - radius.y_},
        {x2 - radius.x_,             y2},
        {x1 + radius.x_,             y2},
        {            x1, y2 - radius.y_},
        {            x1, y1 + radius.y_},
        {x1 + radius.x_,             y1},
    };
    path.MoveTo(corners[7]);
    for (int i = 0; i < 8; i += 2) {
        path.LineTo(corners[i]);
        AppendEllipseArc(path, corners[i], corners[i + 1], radius, 0.0, false, true);
    }
    path.Close();
}

/**
 * @brief Enforces the nonnegative shape dimensions defined by SVG.
 * @param size Pair of element sizes or radii.
 */
void ValidateSize(Point size) {
    if (size.x_ < 0.0 || size.y_ < 0.0) {
        InvalidSvg("SVG shape dimensions must be nonnegative");
    }
}

}

/**
 * @brief Reads and resolves a length attribute in the current viewport.
 * @param element Input XML element.
 * @param name Length attribute name.
 * @param reference Percentage reference length.
 * @param fallback Value in user units if absent.
 * @return Resolved length.
 */
double
ReadSvgLength(const XmlNode& element, std::string_view name, double reference, double fallback) {
    const auto value = element.Attribute(name);
    return value ? ReadSvgLength(*value, reference) : fallback;
}

/**
 * @brief Builds one native path from a recognized SVG element.
 * @param kind Element name after namespace resolution.
 * @param element Shape attributes.
 * @param viewport Viewport width and height in current user units.
 * @return Geometry, or no value when the element is a container or unsupported.
 */
std::optional<Path> ReadSvgShape(std::string_view kind, const XmlNode& element, Point viewport) {
    Path path;
    if (kind == "path") {
        return ParseSvgPath(element.Attribute("d").value_or(""));
    }
    if (kind == "rect") {
        const Point origin = {
            ReadSvgLength(element, "x", viewport.x_),
            ReadSvgLength(element, "y", viewport.y_),
        };
        const Point size = {
            ReadSvgLength(element, "width", viewport.x_),
            ReadSvgLength(element, "height", viewport.y_),
        };
        const auto rx     = element.Attribute("rx");
        const auto ry     = element.Attribute("ry");
        Point      radius = {
            rx ? ReadSvgLength(*rx, viewport.x_) : 0.0,
            ry ? ReadSvgLength(*ry, viewport.y_) : 0.0,
        };
        if (!rx) {
            radius.x_ = radius.y_;
        }
        if (!ry) {
            radius.y_ = radius.x_;
        }
        ValidateSize(size);
        ValidateSize(radius);
        if (size.x_ > 0.0 && size.y_ > 0.0) {
            AddRoundedRect(path, origin, size, radius);
        }
    } else if (kind == "circle" || kind == "ellipse") {
        const Point center = {
            ReadSvgLength(element, "cx", viewport.x_),
            ReadSvgLength(element, "cy", viewport.y_),
        };
        Point radius;
        if (kind == "circle") {
            const double reference =
                std::hypot(viewport.x_, viewport.y_) / std::numbers::sqrt2_v<double>;
            const double r = ReadSvgLength(element, "r", reference);
            radius         = {r, r};
        } else {
            radius = {
                ReadSvgLength(element, "rx", viewport.x_),
                ReadSvgLength(element, "ry", viewport.y_),
            };
        }
        ValidateSize(radius);
        if (radius.x_ != 0.0 && radius.y_ != 0.0) {
            AddEllipse(path, center, radius);
        }
    } else if (kind == "line") {
        path.MoveTo({
            ReadSvgLength(element, "x1", viewport.x_),
            ReadSvgLength(element, "y1", viewport.y_),
        });
        path.LineTo({
            ReadSvgLength(element, "x2", viewport.x_),
            ReadSvgLength(element, "y2", viewport.y_),
        });
    } else if (kind == "polyline" || kind == "polygon") {
        NumberList points(element.Attribute("points").value_or(""));
        if (points.Empty()) {
            return path;
        }
        path.MoveTo(points.ReadPoint());
        while (!points.Empty()) {
            path.LineTo(points.ReadPoint());
        }
        if (kind == "polygon") {
            path.Close();
        }
    } else {
        return std::nullopt;
    }
    return path;
}

}
