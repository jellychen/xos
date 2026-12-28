/**
 * @file vector.cc
 * @brief Lower independent contiguous float lanes to four-wide ASM operations.
 */

#include "compile.h"

#include <array>

namespace XOS::Parallix::CpuJit {

ASM::Code CompileVector(const Kernel& kernel) {
#if defined(__aarch64__) && !defined(__AARCH64EB__) && !defined(__arm64e__)
    using enum ASM::Opcode;
    constexpr auto layout = ASM::VectorLayout(16, 4);
    // x0 and x1 are byte offsets. x2 points to the binding table, x4 is
    // the increment, x5 is scratch, x6 holds metadata, x7..x17 are bases.
    const auto                   nodes = kernel.Nodes();
    std::array<std::uint8_t, 48> values{};
    if (nodes.size() > values.size() || kernel.Buffers().size() > 11 || kernel.HasCollectives()) {
        return {};
    }
    std::vector<ASM::Instruction> code{
        {CONSTANT, 4, 0, 0, 16}
    };
    if (!kernel.Parameters().empty()) {
        code.push_back({LOAD64, 6, 2});
    }
    for (std::size_t slot = 0; slot < kernel.Buffers().size(); ++slot) {
        code.push_back(
            {LOAD64, static_cast<std::uint8_t>(7 + slot), 2, 0, (slot + 1) * sizeof(ASM::Word)});
    }

    // Only [Tid()] accesses are independent across lanes. Validation already
    // forbids aliases involving a writer. Preserve all reads and writes in order.
    std::vector<ASM::Instruction> body{{LABEL}};
    std::uint8_t                  next    = 32;
    auto                          uniform = static_cast<std::uint8_t>(7 + kernel.Buffers().size());
    const auto scalar = [&](std::size_t id) { return values[id] && values[id] < 32; };
    const auto copy   = [&](std::uint8_t dst, std::uint8_t src) {
        if (dst < 32) {
            body.push_back({MOVE, dst, src});
        } else {
            body.push_back({V_COPY, dst, src, 0, layout});
        }
    };
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto& node = nodes[i];
        const auto& args = node.inputs_;
        const auto  op   = node.op_;
        if (op == Op::INPUT || op == Op::BUFFER || op == Op::TID) {
            continue;
        }
        // Uniformity is inductive. TID can only be used as an address,
        // never as a counter, condition or arithmetic operand. A divergent
        // test or assignment rejects the entire four-lane program.
        if (op == Op::WHILE) {
            body.push_back({LABEL, 0, 0, 0, i + 1});
            continue;
        }
        if (op == Op::TEST) {
            if (!scalar(args[0])) {
                return {};
            }
            body.push_back({JUMP_ZERO, 0, values[args[0]], 0, nodes[node.data_].data_ + 1});
            continue;
        }
        if (op == Op::END) {
            if (nodes[node.data_].op_ != Op::WHILE) {
                return {};
            }
            body.push_back({JUMP, 0, 0, 0, node.data_ + 1});
            body.push_back({LABEL, 0, 0, 0, i + 1});
            continue;
        }
        if (op == Op::SET) {
            if (!values[args[0]] || !values[args[1]] || scalar(args[0]) != scalar(args[1])) {
                return {};
            }
            copy(values[args[0]], values[args[1]]);
            continue;
        }
        if (op != Op::STORE) {
            if (node.type_ == "f32" || node.type_ == "local<f32>") {
                if (next >= 64) {
                    return {};
                }
                values[i] = next;
                next += 2;
            } else if (
                uniform < 18 &&
                (node.type_ == "u32" || node.type_ == "local<u32>" || node.type_ == "bool")) {
                values[i] = uniform++;
            } else {
                return {};
            }
        }
        if (op == Op::LOCAL || op == Op::GET) {
            if (!values[args[0]] || scalar(i) != scalar(args[0])) {
                return {};
            }
            copy(values[i], values[args[0]]);
            continue;
        }
        if (scalar(i)) {
            if (op == Op::UINT) {
                code.push_back({CONSTANT, values[i], 0, 0, node.data_});
            } else if (
                (op == Op::ADD || op == Op::SUB || op == Op::LT || op == Op::LE) &&
                scalar(args[0]) && scalar(args[1])) {
                const auto binary = op == Op::ADD   ? ADD32
                                    : op == Op::SUB ? SUB32
                                    : op == Op::LT  ? ULT32
                                                    : ULE32;
                body.push_back({binary, values[i], values[args[0]], values[args[1]]});
            } else {
                return {};
            }
            continue;
        }
        if (op == Op::LOAD || op == Op::STORE) {
            const auto& base = nodes[args[0]];
            if ((base.op_ != Op::INPUT && base.op_ != Op::BUFFER) ||
                nodes[args[1]].op_ != Op::TID || base.data_ >= kernel.Buffers().size()) {
                return {};
            }
            body.push_back({ADD, 5, static_cast<std::uint8_t>(7 + base.data_), 0});
            if (op == Op::LOAD) {
                body.push_back({V_LOAD, values[i], 5, 0, layout});
            } else {
                if (values[args[2]] < 32) {
                    return {};
                }
                body.push_back({V_STORE, 0, 5, values[args[2]], layout});
            }
            continue;
        }
        if (op == Op::LITERAL || op == Op::PARAM) {
            // Broadcast once per range. Parameters are read from the current launch.
            if (op == Op::LITERAL) {
                code.push_back({CONSTANT, 5, 0, 0, node.data_});
            } else {
                code.push_back({LOAD32, 5, 6, 0, (5 + node.data_) * 4});
            }
            code.push_back({V_SPLAT, values[i], 5, 0, layout});
            continue;
        }
        ASM::Opcode binary;
        switch (op) {
        case Op::ADD: binary = V_FADD; break;
        case Op::SUB: binary = V_FSUB; break;
        case Op::MUL: binary = V_FMUL; break;
        case Op::DIV: binary = V_FDIV; break;
        default:      return {};
        }
        if (values[args[0]] < 32 || values[args[1]] < 32) {
            return {};
        }
        body.push_back({binary, values[i], values[args[0]], values[args[1]], layout});
    }
    code.insert(code.end(), body.begin(), body.end());
    code.push_back({ADD, 0, 0, 4});
    code.push_back({NE, 5, 0, 1});
    code.push_back({JUMP_NONZERO, 0, 5});
    code.push_back({RETURN});
    return ASM::CompileFunction(code, ASM::Optimization::BALANCED);
#else
    (void)kernel;
    return {};
#endif
}

}  // namespace XOS::Parallix::CpuJit
