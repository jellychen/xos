/**
 * @file wgsl.cc
 * @brief Generate WGSL source with a guarded one-dimensional entry point.
 */

#include "wgsl.h"

#include "../../core/ir/statements.h"

#include <algorithm>

namespace XOS::Parallix::WebGpu {

/**
 * @brief Generate WGSL source with a guarded one-dimensional entry point.
 * @param kernel Frozen program, borrowed for this call.
 * @return Owned source with entry compute_main.
 * @throws std::invalid_argument If the target cannot lower this graph.
 */
std::string Generate(const Kernel& kernel) {
    CheckSupport(kernel, "WGSL");

    /*
     * Use declaration slots, never user-supplied identifiers, in device code.
     */
    std::string source = "";
    /*
     * WGSL sqrt may be lowered to x * inverseSqrt(x). Extract 24 exact
     * digits from the 48-bit radicand instead, then round by the residual.
     * The partial remainder fits in 26 bits at every step.
     */
    if (std::ranges::any_of(kernel.Nodes(), [](const auto& n) { return n.op_ == Op::SQRT; })) {
        source += R"(
fn rounded_sqrt(x: f32) -> f32 {
    let bits = bitcast<u32>(x);
    let mag = bits & 0x7fffffffu;
    if (mag == 0u || mag > 0x7f800000u) { return x; }
    if (bits != mag) {
        let invalid = 0x7fc00000u;
        return bitcast<f32>(invalid);
    }
    if (mag == 0x7f800000u) { return x; }
    let e = mag >> 23u;
    let n = select(0u, countLeadingZeros(mag) - 8u, e == 0u);
    let biased = max(1u,e) + 127u - n;
    var stream = (((mag & 0x7fffffu) << n) | 0x800000u) << (7u + (biased & 1u));
    var root = 0u;
    var r = 0u;
    for (var i = 0u; i < 24u; i++) {
        r = (r << 2u) | (stream >> 30u);
        stream <<= 2u;
        let delta = (root << 2u) + 1u;
        let take = delta <= r;
        r = select(r, r - delta, take);
        root = (root << 1u) + select(0u, 1u, take);
    }
    return bitcast<f32>((((biased >> 1u) - 1u) << 23u) + root + select(0u, 1u, root < r));
}
)";
    }

    const auto count = std::to_string(kernel.Buffers().size() + kernel.AtomicSlots());
    if (kernel.HasCollectives()) {
        source += "var<workgroup> group_words: array<u32, " + std::to_string(kernel.GroupWords()) +
                  ">;\n";
    }
    for (const auto& node : kernel.Nodes()) {
        if (node.op_ != Op::BUFFER && node.op_ != Op::INPUT) {
            continue;
        }
        const auto id    = std::to_string(node.data_);
        const bool input = node.op_ == Op::INPUT;
        source += "@group(0) @binding(" + id + ") var<storage, " + (input ? "read" : "read_write") +
                  "> b" + id + ": array<f32>;\n";
    }

    /*
     * Place typed atomic bindings after all scalar arrays, before metadata.
     */
    for (std::size_t i = 0; i < kernel.AtomicSlots(); ++i) {
        const auto id      = std::to_string(i);
        const auto binding = std::to_string(kernel.Buffers().size() + i);
        source += "@group(0) @binding(" + binding + ") var<storage, read_write> a" + id +
                  ": array<atomic<u32>>;\n";
    }
    source += "@group(0) @binding(" + count +
              ") var<storage, read> launch_args: array<u32>;\n@compute @workgroup_size(" +
              std::to_string(kernel.BlockSize()) +
              ")\nfn compute_main(@builtin(global_invocation_id) gid: vec3<u32>) {\n    let lane = "
              "gid.x;\n";
    if (!kernel.HasCollectives()) {
        source += "    if (lane >= launch_args[0]) { return; }\n";
    }
    return source +
           Detail::EmitStatements(
               kernel, {Backend::WEBGPU, "bitcast<f32>", "u32", "f32", "abs", "min", "max", true}) +
           "}\n";
}

}  // namespace XOS::Parallix::WebGpu
