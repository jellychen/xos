/**
 * @file source.cc
 * @brief Emit pointer arguments and workgroup storage for the Level Zero kernel ABI.
 */

#include "source.h"

#include "../../core/ir/statements.h"

namespace XOS::Parallix::LevelZero {

/**
 * @brief Generate the OpenCL C input of an Intel SPIR-V Kernel module.
 * @param kernel Frozen graph after physical addressing and collective lowering.
 * @return Program with a compute_main kernel entry point.
 * @throws std::invalid_argument For unlowered or unsupported nodes.
 */
std::string Generate(const Kernel& kernel) {
    CheckSupport(kernel, "Level Zero");
    std::string source = "#pragma OPENCL FP_CONTRACT OFF\n__kernel void compute_main(";
    for (const auto& node : kernel.Nodes()) {
        if (node.op_ == Op::INPUT || node.op_ == Op::BUFFER) {
            source += node.op_ == Op::INPUT ? "global const float* b" : "global float* b";
            source += std::to_string(node.data_) + ", ";
        }
    }
    for (std::size_t slot = 0; slot < kernel.AtomicSlots(); ++slot) {
        source += "volatile global uint* a" + std::to_string(slot) + ", ";
    }

    /*
     * The driver sets the group width explicitly. Keep all lanes active in
     * masked tail groups until their final local-memory synchronization.
     */
    source += "global const uint* launch_args) {\n    uint lane = (uint)get_global_id(0);\n";
    if (kernel.HasCollectives()) {
        source += "    local uint group_words[" + std::to_string(kernel.GroupWords()) + "];\n";
    } else {
        source += "    if (lane >= launch_args[0]) return;\n";
    }
    return source +
           Detail::EmitStatements(
               kernel, {Backend::LEVEL_ZERO, "as_float", "uint", "float", "fabs", "fmin", "fmax"}) +
           "}\n";
}

}  // namespace XOS::Parallix::LevelZero
