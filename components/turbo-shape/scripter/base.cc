/**
 * @file base.cc
 * @brief Validates scripting inputs and exposes basic geometry and worker queries.
 */

#include "modules.h"

#include "base/parallel/parallel.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>

#include <glm/geometric.hpp>

namespace XOS::TS::Scripter::Detail {

/**
 * @brief Checks optional parameters before any geometric allocation or mutation.
 * @param args Remaining positional and keyword arguments.
 * @param names Accepted names in positional order.
 * @throws std::invalid_argument For excessive, repeated or unrecognized arguments.
 */
void CheckArguments(const Py::Arguments& args, std::initializer_list<std::string_view> names) {
    if (args.Size() > names.size()) {
        throw std::invalid_argument("too many arguments");
    }
    for (const auto& entry : args.Keywords<std::map<std::string, Py::Object>>()) {
        const auto pos = std::find(names.begin(), names.end(), entry.first);
        if (pos == names.end() || size_t(pos - names.begin()) < args.Size()) {
            throw std::invalid_argument("unknown or repeated argument " + entry.first);
        }
    }
}

/**
 * @brief Validates lengths and sampling intervals.
 * @param value Measurement in model units.
 * @return The unchanged positive value.
 * @throws std::invalid_argument If the input is nonfinite or nonpositive.
 */
float Positive(float value) {
    if (!std::isfinite(value) || value <= 0) {
        throw std::invalid_argument("expected a positive finite measurement");
    }
    return value;
}

/**
 * @brief Validates and imports one vector.
 * @param point Three Cartesian components.
 * @return Finite native vector.
 * @throws std::invalid_argument If a coordinate is not finite.
 */
glm::vec3 Vector(const Point& point) {
    for (auto value : point) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument("expected finite coordinates");
        }
    }
    return {point[0], point[1], point[2]};
}

/**
 * @brief Verifies all address ranges independently of any geometric quality test.
 * @param points Source positions.
 * @param faces Per-face vertex indices.
 * @return Size of the flattened corner buffer.
 * @throws std::exception For invalid dimensions, coordinates, indices or ranges.
 */
size_t CheckPolygons(const Points& points, const Faces& faces) {
    if (points.size() < 3 || points.size() > INT32_MAX || faces.empty()) {
        throw std::invalid_argument("expected nonempty indexed polygons");
    }
    for (const auto& p : points) {
        Vector(p);
    }
    size_t count = 0;
    for (const auto& ring : faces) {
        if (ring.size() < 3 || ring.size() > INT32_MAX - count) {
            throw std::invalid_argument("unsupported polygon size");
        }
        for (auto index : ring) {
            if (index >= points.size()) {
                throw std::out_of_range("polygon vertex out of range");
            }
        }
        count += ring.size();
    }
    return count;
}

/**
 * @brief Exports elementary native vector calculations and the worker limit.
 * @param module Python package receiving the bindings.
 * @throws std::exception If the interpreter rejects a binding.
 */
void BindBase(const Py::Object& module) {
    module.Bind<&Base::Concurrency>("concurrency")
        .Bind(
            "distance",
            [](const Point& a, const Point& b) {
                return glm::distance(glm::dvec3(Vector(a)), glm::dvec3(Vector(b)));
            })
        .Bind(
            "dot",
            [](const Point& a, const Point& b) {
                return glm::dot(glm::dvec3(Vector(a)), glm::dvec3(Vector(b)));
            })
        .Bind("cross", [](const Point& a, const Point& b) {
            const auto p = glm::cross(glm::dvec3(Vector(a)), glm::dvec3(Vector(b)));
            return std::array<double, 3>{p.x, p.y, p.z};
        });
}

}
