/**
 * @file msl.cc
 * @brief Generate MSL source with a guarded one-dimensional entry point.
 */

#include "msl.h"

#include "../../core/ir/statements.h"

namespace XOS::Parallix::Metal {

/**
 * @brief Generate MSL source with a guarded one-dimensional entry point.
 * @param kernel Frozen program, borrowed for this call.
 * @return Owned source with entry compute_main.
 * @throws std::invalid_argument If the target cannot lower this graph.
 */
std::string Generate(const Kernel& kernel) {
    CheckSupport(kernel, "MSL");

    /*
     * Use declaration slots, never user-supplied identifiers, in device code.
     */
    std::string source =
        "#include <metal_stdlib>\nusing namespace metal;\nkernel void compute_main(";
    const auto count = std::to_string(kernel.Buffers().size() + kernel.AtomicSlots());
    for (const auto& node : kernel.Nodes()) {
        if (node.op_ != Op::BUFFER && node.op_ != Op::INPUT) {
            continue;
        }
        const auto id    = std::to_string(node.data_);
        const bool input = node.op_ == Op::INPUT;
        source += "device " + std::string(input ? "const " : "") + "float* b" + id + " [[buffer(" +
                  id + ")]], ";
    }

    /*
     * Place typed atomic bindings after all scalar arrays, before metadata.
     */
    for (std::size_t i = 0; i < kernel.AtomicSlots(); ++i) {
        const auto id      = std::to_string(i);
        const auto binding = std::to_string(kernel.Buffers().size() + i);
        source += "device atomic_uint* a" + id + " [[buffer(" + binding + ")]], ";
    }
    source += "device const uint* launch_args [[buffer(" + count +
              ")]], uint lane [[thread_position_in_grid]]) {\n";
    source += kernel.HasCollectives() ? "    threadgroup uint group_words[" +
                                            std::to_string(kernel.GroupWords()) + "];\n"
                                      : "    if (lane >= launch_args[0]) return;\n";
    return source +
           Detail::EmitStatements(
               kernel, {Backend::METAL, "as_type<float>", "uint", "float", "fabs", "min", "max"}) +
           "}\n";
}

}  // namespace XOS::Parallix::Metal
