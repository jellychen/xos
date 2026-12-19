/**
 * @file boolean.cc
 * @brief Binds solid set operations and the editable surface boolean generator.
 */

#include "modules.h"

#include "boolean/csg-polygon-builder.h"
#include "boolean/csg-polygon.h"
#include "boolean/csg.h"

#ifdef TS_HAS_SURFACE
#include "surface/boolean/boolean-generator.h"
#include "surface/mesh.h"
#endif

namespace XOS::TS::Scripter::Detail {

namespace {

/**
 * @brief Builds a consistently oriented solid from a strict axis-aligned interval.
 * @param low Minimum coordinates.
 * @param high Maximum coordinates.
 * @return Native box operand independent of the optional polygon module.
 * @throws std::invalid_argument For empty or nonfinite intervals.
 */
std::shared_ptr<CsgPolygon> Box(const Point& low, const Point& high) {
    const auto a = Vector(low), b = Vector(high);
    if (!(a.x < b.x && a.y < b.y && a.z < b.z)) {
        throw std::invalid_argument("expected strictly increasing box limits");
    }
    CsgPolygonBuilder builder;
    for (int i = 0; i < 8; ++i) {
        builder.AddVertex(i & 1 ? b.x : a.x, i & 2 ? b.y : a.y, i & 4 ? b.z : a.z);
    }
    builder.AddFace(0, 2, 3, 1);
    builder.AddFace(4, 5, 7, 6);
    builder.AddFace(0, 1, 5, 4);
    builder.AddFace(2, 6, 7, 3);
    builder.AddFace(0, 4, 6, 2);
    builder.AddFace(1, 3, 7, 5);
    return builder.Build();
}

}

/**
 * @brief Keeps successful empty sets distinct from rejected boolean operations.
 * @param module Python package receiving the bindings.
 * @param types Native classes registered in the same interpreter.
 * @throws std::exception If the interpreter rejects a binding.
 */
void BindBoolean(const Py::Object& module, Types& types) {
    types.solid_.Property<&CsgPolygon::Empty>("empty")
        .Property<&CsgPolygon::FacesCount>("face_count")
        .Property<&CsgPolygon::VerticesCount>("vertex_count");
    const auto& type = types.solid_;
    module.Bind(
        "box", [type](const Point& low, const Point& high) { return type.Wrap(Box(low, high)); });
    using Solid          = std::shared_ptr<CsgPolygon>;
    const auto operation = [type](Boolean op) {
        return [type, op](const Solid& left, const Solid& right) {
            auto result = std::make_shared<CsgPolygon>();
            if (!Compute(left.get(), right.get(), result.get(), op)) {
                throw std::runtime_error("solid boolean rejected");
            }
            return type.Wrap(std::move(result));
        };
    };
    module.Bind("union", operation(Boolean::UNION))
        .Bind("intersection", operation(Boolean::INTERSECTION))
        .Bind("difference", operation(Boolean::A_NOT_B))
        .Bind("symmetric_difference", operation(Boolean::XOR));
}

#ifdef TS_HAS_SURFACE
/**
 * @brief Keeps the original operands intact while evaluating a surface boolean.
 * @param module Python package receiving the bindings.
 * @param types Native classes registered in the same interpreter.
 * @throws std::exception If the interpreter rejects a binding.
 */
void BindSurfaceBoolean(const Py::Object& module, Types& types) {
    const auto operation = [type = types.mesh_](Boolean op) {
        return [type, op](const Mesh& left, const Mesh& right) {
            Surface::BooleanGenerator generator;
            generator.Append(right, op);
            auto result = generator.Preview(*left);
            if (result && result->IsEmpty()) {
                return type.Wrap(std::move(result));
            }
            return SolidSurface(type, std::move(result));
        };
    };
    module.Bind("union", operation(Boolean::UNION))
        .Bind("intersection", operation(Boolean::INTERSECTION))
        .Bind("difference", operation(Boolean::A_NOT_B))
        .Bind("symmetric_difference", operation(Boolean::XOR));
}
#endif

}
