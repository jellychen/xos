/**
 * @file modifier.cc
 * @brief Keeps the native modifier stack and its validated COW prefixes across script calls.
 */

#include "modules.h"

#include "surface/algorithms/smoothing.h"
#include "surface/doctor/doctor.h"
#include "surface/modifier/modifier-stack.h"
#include "surface/operator/deformation/op.h"
#include "surface/operator/face/op.h"

#include <glm/gtc/matrix_transform.hpp>

namespace XOS::TS::Scripter::Detail {

/**
 * @brief Registers editable native stages and transactional stack evaluation.
 * @param module Python package receiving the bindings.
 * @param types Native classes registered in the same interpreter.
 * @throws std::exception If the interpreter rejects a binding.
 */
void BindSurfaceModifier(const Py::Object& module, Types& types) {
    using Stack = Surface::ModifierStack;
    using Owner = std::shared_ptr<Stack>;
    auto stack  = module.BindClass<Stack>("Stack");
    stack.Property<&Stack::Count>("count")
        .Method<&Stack::Remove>("remove")
        .Method<&Stack::Move>("move")
        .Method<&Stack::MoveUp>("move_up")
        .Method<&Stack::MoveDown>("move_down")
        .Method<&Stack::Clear>("clear")
        .Method<&Stack::IsEnabled>("is_enabled")
        .Method<&Stack::SetEnabled>("set_enabled")
        .Method<&Stack::Invalidate>("invalidate");

    /*
     * Store only native values in the stack. Its evaluation does not rely on
     * a Python frame, callbacks, borrowed arrays or the interpreter lifetime.
     */
    module
        .Bind(
            "add_translate",
            [](const Owner& stack, const Point& amount) {
                const auto matrix = glm::translate(glm::mat4(1), Vector(amount));
                return stack->Append([matrix](Mesh& mesh) {
                    return Surface::DeformationOps::OP(mesh).Transform(matrix);
                });
            })
        .Bind(
            "add_subdivision",
            [](const Owner& stack) {
                return stack->Append(
                    [](Mesh& mesh) { return Surface::FaceOps::OP(mesh).CatmullClark(); });
            })
        .Bind(
            "add_triangulate",
            [](const Owner& stack) {
                return stack->Append(
                    [](Mesh& mesh) { return Surface::FaceOps::OP(mesh).Triangulate(); });
            })
        .Bind(
            "add_smooth",
            [](const Owner& stack, unsigned iterations) {
                return stack->Append([iterations](Mesh& mesh) {
                    return Surface::TryExplicitSmoothing(*mesh, iterations, false);
                });
            })
        .Bind(
            "preview",
            [type = types.mesh_](const Owner& stack, const Mesh& source) {
                if (!source->IsManifoldSurface(true)) {
                    throw std::invalid_argument("modifier input must be closed");
                }
                return SolidSurface(type, stack->Preview(*source));
            })
        .Bind("apply", [](const Owner& stack, const Mesh& source) {
            if (!source->IsManifoldSurface(true)) {
                return false;
            }

            /*
             * Validate the final closed version before consuming the editable
             * stack. Apply reuses the same checked native prefix.
             */
            auto candidate = stack->Preview(*source);
            if (!candidate || !Surface::Doctor::Inspect(*candidate).IsClean()) {
                return false;
            }
            return stack->Apply(*source);
        });
}

}
