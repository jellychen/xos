/**
 * @file source.cc
 * @brief Lower scalar kernels to OpenCL C 1.2 with explicit address spaces.
 */

#include "source.h"

#include "../../core/ir/statements.h"

namespace XOS::Parallix::OpenCl {

/**
 * @brief Generate an entry with numbered buffers, atomics and packed metadata.
 * @param kernel Borrowed graph with validated scalar operations.
 * @return Owned OpenCL program for the selected adapter.
 * @throws std::invalid_argument If a node cannot execute on this target.
 */
std::string Generate(const Kernel& kernel) {
    CheckSupport(kernel, "OpenCL");

    /*
     * Disable contraction in every block. Keep a uniform workgroup width so
     * padded reductions use the same lane numbering as the graph recorder.
     */
    std::string source =
        "#pragma OPENCL FP_CONTRACT OFF\n"
        "__attribute__((reqd_work_group_size(" +
        std::to_string(kernel.BlockSize()) + ", 1, 1)))\n__kernel void compute_main(";
    for (const auto& node : kernel.Nodes()) {
        if (node.op_ == Op::BUFFER || node.op_ == Op::INPUT) {
            source += node.op_ == Op::INPUT ? "__global const float* b" : "__global float* b";
            source += std::to_string(node.data_) + ", ";
        }
    }
    for (std::size_t i = 0; i < kernel.AtomicSlots(); ++i) {
        source += "volatile __global uint* a" + std::to_string(i) + ", ";
    }
    source += "__global const uint* launch_args) {\n    uint lane = (uint)get_global_id(0);\n";
    if (kernel.HasCollectives()) {
        source += "    __local uint group_words[" + std::to_string(kernel.GroupWords()) + "];\n";
    } else {
        source += "    if (lane >= launch_args[0]) return;\n";
    }
    return source +
           Detail::EmitStatements(
               kernel, {Backend::OPENCL, "as_float", "uint", "float", "fabs", "fmin", "fmax"}) +
           "}\n";
}

}  // namespace XOS::Parallix::OpenCl
