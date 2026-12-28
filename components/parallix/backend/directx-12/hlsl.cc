/**
 * @file hlsl.cc
 * @brief Generate HLSL source with a guarded one-dimensional entry point.
 */

#include "hlsl.h"

#include "../../core/ir/statements.h"

namespace XOS::Parallix::DirectX12 {

/**
 * @brief Generate HLSL source with a guarded one-dimensional entry point.
 * @param kernel Frozen program, borrowed for this call.
 * @return Owned source with entry compute_main.
 * @throws std::invalid_argument If the target cannot lower this graph.
 */
std::string Generate(const Kernel& kernel) {
    CheckSupport(kernel, "HLSL");

    /*
     * Use declaration slots, never user-supplied identifiers, in device code.
     */
    std::string source = "";
    const auto  count  = std::to_string(kernel.Buffers().size() + kernel.AtomicSlots());
    if (kernel.HasCollectives()) {
        source += "groupshared uint group_words[" + std::to_string(kernel.GroupWords()) + "];\n";
    }
    for (const auto& node : kernel.Nodes()) {
        if (node.op_ != Op::BUFFER && node.op_ != Op::INPUT) {
            continue;
        }
        const auto id    = std::to_string(node.data_);
        const bool input = node.op_ == Op::INPUT;
        source += std::string(input ? "" : "RW") + "StructuredBuffer<float> b" + id +
                  " : register(" + (input ? "t" : "u") + id + ");\n";
    }

    /*
     * Place typed atomic bindings after all scalar arrays, before metadata.
     */
    for (std::size_t i = 0; i < kernel.AtomicSlots(); ++i) {
        const auto id      = std::to_string(i);
        const auto binding = std::to_string(kernel.Buffers().size() + i);
        source += "RWStructuredBuffer<uint> a" + id + " : register(u" + binding + ");\n";
    }
    source += "StructuredBuffer<uint> launch_args : register(t" + count + ");\n[numthreads(" +
              std::to_string(kernel.BlockSize()) +
              ", 1, 1)]\nvoid compute_main(uint3 gid : SV_DispatchThreadID) {\n    uint lane = "
              "gid.x;\n";
    if (!kernel.HasCollectives()) {
        source += "    if (lane >= launch_args[0]) return;\n";
    }
    return source +
           Detail::EmitStatements(
               kernel, {Backend::DIRECTX_12, "asfloat", "uint", "float", "abs", "min", "max"}) +
           "}\n";
}

}  // namespace XOS::Parallix::DirectX12
