/**
 * @file source.cc
 * @brief Emit HIPRTC kernels for AMD wavefronts using the graph workgroup width.
 */

#include "source.h"

#include "../../core/ir/statements.h"

namespace XOS::Parallix::Hip {

/**
 * @brief Lower the validated graph to device C++ with an unmangled module entry.
 * @param kernel Borrowed graph to specialize.
 * @return Owned HIPRTC source without dependencies on user headers.
 * @throws std::invalid_argument For unsupported device operations.
 */
std::string Generate(const Kernel& kernel) {
    CheckSupport(kernel, "HIP");

    /*
     * Runtime compilation supplies device built-ins. Reserve shared memory
     * for the recorded group, independent of the hardware wavefront width.
     */
    std::string source = "extern \"C\" __global__ void compute_main(";
    for (const auto& node : kernel.Nodes()) {
        if (node.op_ == Op::INPUT || node.op_ == Op::BUFFER) {
            source += node.op_ == Op::INPUT ? "const float* b" : "float* b";
            source += std::to_string(node.data_) + ", ";
        }
    }
    for (std::size_t i = 0; i < kernel.AtomicSlots(); ++i) {
        source += "unsigned int* a" + std::to_string(i) + ", ";
    }
    source +=
        "const unsigned int* launch_args) {\n"
        "    unsigned int lane = blockIdx.x * blockDim.x + threadIdx.x;\n";
    if (kernel.HasCollectives()) {
        source += "    __shared__ unsigned int group_words[" + std::to_string(kernel.GroupWords()) +
                  "];\n";
    } else {
        source += "    if (lane >= launch_args[0]) return;\n";
    }
    return source +
           Detail::EmitStatements(
               kernel,
               {Backend::HIP,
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

}  // namespace XOS::Parallix::Hip
