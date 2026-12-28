/**
 * @file source.cc
 * @brief Generate CUDA C++ source with a guarded one-dimensional entry point.
 */

#include "source.h"

#include "../../core/ir/statements.h"

namespace XOS::Parallix::Cuda {

/**
 * @brief Generate CUDA C++ source with a guarded one-dimensional entry point.
 * @param kernel Frozen program, borrowed for this call.
 * @return Owned source with entry compute_main.
 * @throws std::invalid_argument If the target cannot lower this graph.
 */
std::string Generate(const Kernel& kernel) {
    CheckSupport(kernel, "CUDA C++");

    /*
     * Use declaration slots, never user-supplied identifiers, in device code.
     */
    std::string source = "extern \"C\" __global__ void compute_main(";
    for (const auto& node : kernel.Nodes()) {
        if (node.op_ != Op::BUFFER && node.op_ != Op::INPUT) {
            continue;
        }
        const auto id    = std::to_string(node.data_);
        const bool input = node.op_ == Op::INPUT;
        source += std::string(input ? "const " : "") + "float* b" + id + ", ";
    }

    /*
     * Place typed atomic bindings after all scalar arrays, before metadata.
     */
    for (std::size_t i = 0; i < kernel.AtomicSlots(); ++i) {
        const auto id = std::to_string(i);
        source += "unsigned int* a" + id + ", ";
    }
    source +=
        "const unsigned int* launch_args) {\n    unsigned int lane = blockIdx.x * blockDim.x + "
        "threadIdx.x;\n";
    source += kernel.HasCollectives() ? "    __shared__ unsigned int group_words[" +
                                            std::to_string(kernel.GroupWords()) + "];\n"
                                      : "    if (lane >= launch_args[0]) return;\n";
    return source +
           Detail::EmitStatements(
               kernel,
               {Backend::CUDA,
                "__uint_as_float",
                "unsigned int",
                "float",
                "fabsf",
                "fminf",
                "fmaxf",
                false,
                "f"}) +
           "}\n";
}

}  // namespace XOS::Parallix::Cuda
