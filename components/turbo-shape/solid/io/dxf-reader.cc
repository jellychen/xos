/**
 * @file dxf-reader.cc
 * @brief Imports model-space ASCII DXF curves, including weighted splines and polyline arcs.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "codec.h"

#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using View   = std::string_view;
using Pair   = std::pair<unsigned, View>;
using Fields = std::span<const Pair>;
using Point  = glm::dvec3;

/**
 * @brief Reads one trimmed ASCII line while preserving an empty value line.
 * @param input Unconsumed input.
 * @return Current group code or value.
 */
View Line(View& input) noexcept {
    const auto end   = input.find('\n');
    const auto token = Trim(input.substr(0, end));
    input.remove_prefix(end == input.npos ? input.size() : end + 1);
    return token;
}

/**
 * @brief Reads a single, optionally absent, numeric group with no ambiguous duplicates.
 * @param fields Groups of one entity.
 * @param code Requested group.
 * @param output Value or caller default.
 * @param required Whether the field is mandatory.
 * @return True for a valid group or an omitted optional field.
 */
bool Field(Fields fields, unsigned code, auto& output, bool required = true) {
    bool found = false;
    for (const auto& [key, value] : fields) {
        if (key != code) {
            continue;
        }
        if (found || !Number(value, output)) {
            return false;
        }
        found = true;
    }
    return found || !required;
}

/**
 * @brief Reads an XY point with optional Z.
 * @param fields Entity groups.
 * @param code X group number.
 * @param point Output in the coordinates declared by the entity.
 * @return True for a complete finite point.
 */
bool Position(Fields fields, unsigned code, Point& point) {
    point.z = 0.;
    return Field(fields, code, point.x) && Field(fields, code + 10, point.y) &&
           Field(fields, code + 20, point.z, false);
}

/**
 * @brief Computes the DXF arbitrary-axis basis for circles, arcs and lightweight polylines.
 * @param fields Entity fields with optional extrusion vector.
 * @param x First planar axis.
 * @param y Second planar axis.
 * @param z Unit extrusion direction.
 * @return True for a nonsingular frame.
 */
bool Frame(Fields fields, Point& x, Point& y, Point& z) {
    z = {0., 0., 1.};
    if (!Field(fields, 210, z.x, false) || !Field(fields, 220, z.y, false) ||
        !Field(fields, 230, z.z, false)) {
        return false;
    }
    const auto length = glm::length(z);
    if (!(length > 0.) || !std::isfinite(length)) {
        return false;
    }
    z /= length;
    const auto seed =
        std::abs(z.x) < 1. / 64. && std::abs(z.y) < 1. / 64. ? Point(0, 1, 0) : Point(0, 0, 1);
    x = glm::normalize(glm::cross(seed, z));
    y = glm::cross(z, x);
    return true;
}

/**
 * @brief Decodes an explicit spline polygon and converts Euclidean controls to projective form.
 * @param fields Repeated coordinates, knots and weights.
 * @param result Private geometry collection.
 * @return Whether all declared counts and the spline space agree.
 */
bool Spline(Fields fields, Geometry& result) {
    unsigned degree = 0, n = 0, m = 0;
    if (!Field(fields, 71, degree) || !Field(fields, 72, m) || !Field(fields, 73, n) || !degree ||
        degree > 16 || n <= degree || m != n + degree + 1 || n > fields.size() ||
        m > fields.size()) {
        return false;
    }
    std::vector<double>     knots, weights;
    std::vector<glm::dvec4> controls;
    knots.reserve(m);
    controls.reserve(n);
    bool haveY = false, haveZ = false;
    for (const auto& [code, value] : fields) {
        if (code != 40 && code != 41 && code != 10 && code != 20 && code != 30) {
            continue;
        }
        double number;
        if (!Number(value, number)) {
            return false;
        }
        if (code == 40) {
            knots.push_back(number);
        } else if (code == 41) {
            if (!(number > 0.)) {
                return false;
            }
            weights.push_back(number);
        } else if (code == 10) {
            if (!controls.empty() && !haveY) {
                return false;
            }
            controls.emplace_back(number, 0., 0., 1.);
            haveY = false;
            haveZ = false;
        } else if (code == 20) {
            if (controls.empty() || haveY) {
                return false;
            }
            controls.back().y = number;
            haveY             = true;
        } else {
            if (!haveY || haveZ) {
                return false;
            }
            controls.back().z = number;
            haveZ             = true;
        }
    }
    if (!haveY || knots.size() != m || controls.size() != n ||
        (!weights.empty() && weights.size() != n)) {
        return false;
    }
    for (std::size_t i = 0; i < weights.size(); ++i) {
        controls[i] *= weights[i];
    }
    const auto basis = Basis::Adopt(degree, std::move(knots));
    if (!basis) {
        return false;
    }
    auto curve = Curve::Create(*basis, controls);
    if (!curve) {
        return false;
    }
    result.curves_.push_back(std::move(*curve));
    return true;
}

/**
 * @brief Adds a straight or circular segment defined by a signed DXF bulge.
 * @param a Start in world coordinates.
 * @param b End in world coordinates.
 * @param axis Oriented normal.
 * @param bulge Tangent of one quarter of the signed included angle.
 * @param result Private geometry collection.
 * @return False if the segment cannot be represented.
 */
bool Edge(const Point& a, const Point& b, const Point& axis, double bulge, Geometry& result) {
    std::optional<Curve> curve;
    if (bulge == 0.) {
        curve = Curve::LineChecked(a, b);
    } else {
        const auto center = .5 * (a + b) + .25 * (1. / bulge - bulge) * glm::cross(axis, b - a);
        curve             = Curve::Arc(center, a - center, axis, 4. * std::atan(bulge));
    }
    if (!curve) {
        return false;
    }
    result.curves_.push_back(std::move(*curve));
    return true;
}

/**
 * @brief Streams lightweight polyline vertices, retaining bulges and the closing segment.
 * @param fields Input vertex groups.
 * @param x First object axis.
 * @param y Second object axis.
 * @param z Object plane normal.
 * @param result Private geometry collection.
 * @return True after the declared number of vertices was read.
 */
bool Polyline(Fields fields, const Point& x, const Point& y, const Point& z, Geometry& result) {
    unsigned count = 0, flags = 0;
    double   elevation = 0., width = 0.;
    if (!Field(fields, 90, count) || count < 2 || count > kMaxRecords - result.curves_.size() ||
        !Field(fields, 70, flags, false) || !Field(fields, 38, elevation, false) ||
        !Field(fields, 43, width, false) || width != 0.) {
        return false;
    }
    Point    first{}, previous{};
    double   a = 0., bulge = 0.;
    bool     waiting = false, hasBulge = false;
    unsigned seen = 0;
    for (const auto& [code, value] : fields) {
        if (code == 10) {
            if (waiting || !Number(value, a)) {
                return false;
            }
            waiting = true;
        } else if (code == 20) {
            double b;
            if (!waiting || !Number(value, b)) {
                return false;
            }
            const auto next = a * x + b * y + elevation * z;
            if (!seen) {
                first = next;
            } else if (!Edge(previous, next, z, bulge, result)) {
                return false;
            }
            ++seen;
            previous = next;
            waiting  = false;
            hasBulge = false;
            bulge    = 0.;
        } else if (code == 42) {
            if (!seen || waiting || hasBulge || !Number(value, bulge)) {
                return false;
            }
            hasBulge = true;
        } else if (code == 40 || code == 41) {
            if (!Number(value, width) || width != 0.) {
                return false;
            }
        }
    }
    return seen == count && !waiting && (!(flags & 1u) || Edge(previous, first, z, bulge, result));
}

/**
 * @brief Builds exact model-space geometry and rejects unsupported entity types.
 * @param type Entity name.
 * @param fields Entity groups.
 * @param result Candidate geometry.
 * @return Entity status.
 */
ReadStatus Entity(View type, Fields fields, Geometry& result) {
    if (result.curves_.size() >= kMaxRecords) {
        return ReadStatus::LIMIT;
    }
    double   thickness = 0.;
    unsigned paper     = 0;
    if (!Field(fields, 39, thickness, false) || !Field(fields, 67, paper, false)) {
        return ReadStatus::INVALID;
    }
    if (thickness != 0. || paper) {
        return ReadStatus::UNSUPPORTED;
    }
    if (type == "SPLINE") {
        return Spline(fields, result) ? ReadStatus::SUCCESS : ReadStatus::INVALID;
    }
    Point a, b;
    if (type == "LINE") {
        return Position(fields, 10, a) && Position(fields, 11, b) && Edge(a, b, {}, 0., result)
                   ? ReadStatus::SUCCESS
                   : ReadStatus::INVALID;
    }
    Point x, y, z;
    if (!Frame(fields, x, y, z)) {
        return ReadStatus::INVALID;
    }
    if (type == "LWPOLYLINE") {
        return Polyline(fields, x, y, z, result) ? ReadStatus::SUCCESS : ReadStatus::INVALID;
    }
    if (type != "CIRCLE" && type != "ARC") {
        return ReadStatus::UNSUPPORTED;
    }
    double radius = 0., start = 0., end = 360.;
    if (!Position(fields, 10, a) || !Field(fields, 40, radius) || !(radius > 0.)) {
        return ReadStatus::INVALID;
    }
    if (type == "ARC" && (!Field(fields, 50, start) || !Field(fields, 51, end))) {
        return ReadStatus::INVALID;
    }
    constexpr double kRadians = std::numbers::pi / 180.;
    const auto       sweep    = end > start ? end - start : end - start + 360.;
    if (!(sweep > 0. && sweep <= 360.) || (type == "ARC" && start == end)) {
        return ReadStatus::INVALID;
    }
    const auto center = a.x * x + a.y * y + a.z * z;
    const auto radial = std::cos(start * kRadians) * x + std::sin(start * kRadians) * y;
    auto       curve  = Curve::Arc(center, radius * radial, z, sweep * kRadians);
    if (!curve) {
        return ReadStatus::INVALID;
    }
    result.curves_.push_back(std::move(*curve));
    return ReadStatus::SUCCESS;
}
}

/**
 * @brief Reads ASCII group pairs, using only the model-space entities section.
 * @param bytes Complete source file.
 * @param result Private candidate.
 * @return File status including missing EOF or unhandled entity types.
 */
ReadStatus ReadDxf(std::string_view bytes, Geometry& result) {
    View              section, type;
    bool              opening = false, entities = false;
    std::vector<Pair> fields;
    std::size_t       groups = 0;
    while (!bytes.empty()) {
        unsigned code;
        if (!Number(Line(bytes), code) || bytes.empty()) {
            return ReadStatus::INVALID;
        }
        const auto value = Line(bytes);
        if (code == 999) {
            continue;
        }
        if (opening) {
            if (code != 2 || value.empty() || (value == "ENTITIES" && entities)) {
                return ReadStatus::INVALID;
            }
            section = value;
            entities |= section == "ENTITIES";
            opening = false;
            continue;
        }
        if (code) {
            if (section.empty()) {
                return ReadStatus::INVALID;
            }
            if (section == "ENTITIES") {
                if (type.empty()) {
                    return ReadStatus::INVALID;
                }
                if (++groups > kMaxControls) {
                    return ReadStatus::LIMIT;
                }
                fields.emplace_back(code, value);
            }
            continue;
        }
        if (!type.empty()) {
            const auto status = Entity(type, fields, result);
            if (status != ReadStatus::SUCCESS) {
                return status;
            }
            fields.clear();
            type = {};
        }
        if (value == "EOF") {
            return section.empty() && entities && Trim(bytes).empty() ? ReadStatus::SUCCESS
                                                                      : ReadStatus::INVALID;
        }
        if (value == "SECTION") {
            if (!section.empty()) {
                return ReadStatus::INVALID;
            }
            opening = true;
        } else if (value == "ENDSEC") {
            if (section.empty()) {
                return ReadStatus::INVALID;
            }
            section = {};
        } else if (section == "ENTITIES" && !value.empty()) {
            type = value;
        } else if (section.empty()) {
            return ReadStatus::INVALID;
        }
    }
    return ReadStatus::INVALID;
}
}

}
