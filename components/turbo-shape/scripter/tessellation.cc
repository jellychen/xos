/**
 * @file tessellation.cc
 * @brief Triangulates ordered polygons with native direct and checked policies.
 */

#include "modules.h"

#include "tessellation/tess.h"

#include <numeric>

namespace XOS::TS::Scripter::Detail {

/**
 * @brief Returns triangle indices into the supplied sequence of polygon positions.
 * @param module Python package receiving the bindings.
 * @throws std::exception If the interpreter rejects a binding.
 */
void BindTessellation(const Py::Object& module) {
    module.Bind("triangulate", [](const Points& points, const Py::Arguments& args) {
        CheckArguments(args, {"checked"});
        const auto mode = args.GetOr(0, "checked", false) ? TriangulationMode::CHECKED
                                                          : TriangulationMode::DIRECT;
        if (points.size() < 3 || points.size() > UINT32_MAX / 3) {
            throw std::invalid_argument("expected at least three points in a polygon");
        }

        /*
         * Tess expects a single packed scalar buffer independent of GLM alignment.
         */
        std::vector<float> positions;
        positions.reserve(points.size() * 3);
        for (const auto& p : points) {
            Vector(p);
            positions.insert(positions.end(), p.begin(), p.end());
        }
        Face order(points.size());
        std::iota(order.begin(), order.end(), 0u);
        Tess tess(positions.data());
        tess.Subdivision(order.data(), order.size(), mode);
        if (tess.TrianglesCount() != order.size() - 2) {
            throw std::runtime_error("polygon triangulation failed");
        }
        return Py::Object::From(tess.Triangles());
    });
}

}
