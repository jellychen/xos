/**
 * @file compile.cc
 * @brief Lower the scalar kernel IR to native asm register instructions.
 */

#include "compile.h"

#include "../../core/host-angle.h"
#include "../../core/host-double.h"
#include "../../core/host-gaussian.h"
#include "../../core/host-breakpoint.h"
#include "../../core/nodes/atomic.h"
#include "../../core/view-layout.h"

#include <bit>
#include <cmath>
#include <stdexcept>

namespace XOS::Parallix::CpuJit {

namespace {

using ASM::Opcode;
using ASM::Word;

/**
 * @brief Interrupt the current native worker using the four-word call ABI.
 * @return Zero after the debugger resumes the thread.
 */
Word Interrupt(Word, Word, Word, Word) noexcept {
    Detail::HostBreakpoint();
    return 0;
}

/**
 * @brief Call a statically selected math routine through the native four-word ABI.
 * @tparam operation Scalar operation to evaluate.
 * @tparam Paired Use the angular sampler's paired trigonometric reduction.
 * @param first Float bits of the first operand.
 * @param second Float bits of the optional second operand.
 * @return Float bits of the result.
 */
template <Op operation, bool Paired = false>
Word Math(Word first, Word second, Word, Word) noexcept {
    const auto                  x = std::bit_cast<float>(static_cast<std::uint32_t>(first));
    [[maybe_unused]] const auto y = std::bit_cast<float>(static_cast<std::uint32_t>(second));
    if constexpr (operation == Op::SIN) {
        return std::bit_cast<std::uint32_t>(Paired ? Detail::HostAngle(x)[1] : std::sin(x));
    }
    if constexpr (operation == Op::COS) {
        return std::bit_cast<std::uint32_t>(Paired ? Detail::HostAngle(x)[0] : std::cos(x));
    }
    if constexpr (operation == Op::TRUNC) {
        return std::bit_cast<std::uint32_t>(std::trunc(x));
    }
    if constexpr (operation == Op::FLOOR) {
        return std::bit_cast<std::uint32_t>(std::floor(x));
    }
    if constexpr (operation == Op::CEIL) {
        return std::bit_cast<std::uint32_t>(std::ceil(x));
    }
    if constexpr (operation == Op::TAN) {
        return std::bit_cast<std::uint32_t>(std::tan(x));
    }
    if constexpr (operation == Op::ASIN) {
        return std::bit_cast<std::uint32_t>(std::asin(x));
    }
    if constexpr (operation == Op::ACOS) {
        return std::bit_cast<std::uint32_t>(std::acos(x));
    }
    if constexpr (operation == Op::ATAN) {
        return std::bit_cast<std::uint32_t>(std::atan(x));
    }
    if constexpr (operation == Op::SINH) {
        return std::bit_cast<std::uint32_t>(std::sinh(x));
    }
    if constexpr (operation == Op::COSH) {
        return std::bit_cast<std::uint32_t>(std::cosh(x));
    }
    if constexpr (operation == Op::TANH) {
        return std::bit_cast<std::uint32_t>(std::tanh(x));
    }
    if constexpr (operation == Op::ATAN2) {
        return std::bit_cast<std::uint32_t>(std::atan2(x, y));
    }
    if constexpr (operation == Op::POW) {
        return std::bit_cast<std::uint32_t>(std::pow(x, y));
    }
    if constexpr (operation == Op::EXP) {
        return std::bit_cast<std::uint32_t>(std::exp(x));
    }
    if constexpr (operation == Op::LOG) {
        return std::bit_cast<std::uint32_t>(std::log(x));
    }
    if constexpr (operation == Op::LOG10) {
        return std::bit_cast<std::uint32_t>(std::log10(x));
    }
    if constexpr (operation == Op::ERF) {
        return std::bit_cast<std::uint32_t>(std::erf(x));
    }
    if constexpr (operation == Op::ERFC) {
        return std::bit_cast<std::uint32_t>(std::erfc(x));
    }
    if constexpr (operation == Op::ERFINV || operation == Op::ERFCINV) {
        return std::bit_cast<std::uint32_t>(Detail::HostInverseError(x, operation == Op::ERFCINV));
    }
    if constexpr (operation == Op::LOG2) {
        return std::bit_cast<std::uint32_t>(std::log2(x));
    }
}

}

/**
 * @brief Generate one native loop over a nonempty worker range.
 * @param kernel Checked program with physical array addressing.
 * @return Executable code owning its entry point.
 * @throws std::runtime_error On native compilation failure.
 */
ASM::Code Compile(const Kernel& kernel) {
    /*
     * Registers 0..3 hold the lane, exclusive end, binding pointers and
     * per-worker spill area. Register 4 points to the packed argument words.
     * Registers 5..11 hold operands and addresses, 12 holds the result.
     * Registers 13..15 hold four, one and zero. Keep small graphs in registers.
     */
    using enum Opcode;
    std::vector<ASM::Instruction> code;
    const auto            emit = [&](Opcode       op,
                                     std::uint8_t dst = 0,
                                     std::uint8_t a   = 0,
                                     std::uint8_t b   = 0,
                                     Word         data = 0) { code.push_back({op, dst, a, b, data}); };
    constexpr std::size_t kRegisters = 46;
    const auto            read       = [&](std::size_t id, std::uint8_t dst) {
        if (id < kRegisters) {
            emit(MOVE, dst, static_cast<std::uint8_t>(16 + id));
        } else {
            emit(LOAD32, dst, 3, 0, (id - kRegisters) * 4);
        }
    };
    const auto write = [&](std::size_t id, std::uint8_t src) {
        if (id < kRegisters) {
            emit(MOVE, static_cast<std::uint8_t>(16 + id), src);
        } else {
            emit(STORE32, 0, 3, src, (id - kRegisters) * 4);
        }
    };
    const auto meta = [&](std::uint8_t dst, std::size_t offset) {
        emit(LOAD32, dst, 4, 0, offset * 4);
    };
    emit(LOAD64, 4, 2);
    emit(CONSTANT, 13, 0, 0, 4);
    emit(CONSTANT, 14, 0, 0, 1);
    emit(CONSTANT, 15);
    emit(LABEL, 0, 0, 0, 0);
    const auto nodes = kernel.Nodes();
    for (std::size_t pc = 0; pc < nodes.size(); ++pc) {
        const auto& node    = nodes[pc];
        const auto& args    = node.inputs_;
        const bool  integer = node.type_ == "u32";
        const auto  binary  = [&](Opcode op) {
            read(args[0], 5);
            read(args[1], 6);
            emit(op, 12, 5, 6);
            if (node.nan_inputs_) {
                /*
                 * Preserve the first payload. The hot path needs only a
                 * magnitude test before committing the arithmetic result.
                 */
                emit(CONSTANT, 8, 0, 0, 0x7f800000u);
                emit(F32_ABS, 7, 12);
                emit(ULT32, 7, 8, 7);
                emit(JUMP_ZERO, 0, 7, 0, pc + 1);
                emit(CONSTANT, 9, 0, 0, 0x00400000u);
                for (int j = 1; j >= 0; --j) {
                    if (node.nan_inputs_ & (1u << j)) {
                        const auto reg = static_cast<std::uint8_t>(5 + j);
                        emit(F32_ABS, 7, reg);
                        emit(ULT32, 7, 8, 7);
                        emit(OR32, 10, reg, 9);
                        emit(SELECT, 7, 10, 12);
                        emit(MOVE, 12, 7);
                    }
                }
                /*
                 * Override the first quiet payload only when the right
                 * operand is signaling. No extra work on the finite path.
                 */
                if (node.nan_inputs_ == 3) {
                    emit(CONSTANT, 8, 0, 0, 0x7f800001u);
                    emit(F32_ABS, 7, 6);
                    emit(SUB32, 7, 7, 8);
                    emit(CONSTANT, 8, 0, 0, 0x003fffffu);
                    emit(ULT32, 7, 7, 8);
                    emit(CONSTANT, 8, 0, 0, 0x7fbfffffu);
                    emit(F32_ABS, 10, 5);
                    emit(ULT32, 10, 8, 10);
                    emit(AND32, 7, 7, 10);
                    emit(OR32, 10, 6, 9);
                    emit(SELECT, 7, 10, 12);
                    emit(MOVE, 12, 7);
                }
                emit(LABEL, 0, 0, 0, pc + 1);
            }
        };
        const auto unary = [&](Opcode op) {
            read(args[0], 5);
            emit(op, 12, 5);
        };
        const auto call = [&](ASM::NativeFunction* target) {
            read(args[0], 5);
            if (args.size() > 1) {
                read(args[1], 6);
            }
            emit(CONSTANT, 9, 0, 0, reinterpret_cast<Word>(target));
            emit(CALL, 12, 5, 9);
        };
        const auto address = [&](std::size_t slot) {
            read(args[1], 5);
            emit(LOAD64, 10, 2, 0, (slot + 1) * sizeof(Word));
            emit(MUL, 11, 5, 13);
            emit(ADD, 10, 10, 11);
        };
        switch (node.op_) {
        case Op::BREAKPOINT:
            /*
             * The native call ABI consumes four argument registers even
             * though no operand is passed to the debugger.
             */
            for (std::uint8_t reg = 5; reg < 9; ++reg) {
                emit(MOVE, reg, 15);
            }
            emit(CONSTANT, 9, 0, 0, reinterpret_cast<Word>(&Interrupt));
            emit(CALL, 12, 5, 9);
            continue;
        case Op::INPUT:
        case Op::BUFFER:
        case Op::TABLE:
        case Op::ATOMIC_BUFFER: continue;
        case Op::UINT:
        case Op::LITERAL:       emit(CONSTANT, 12, 0, 0, node.data_); break;
        case Op::GROUP_LOAD:
        case Op::GROUP_STORE:
        case Op::GROUP_BARRIER:
        case Op::EXCHANGE:      throw std::logic_error("Unlowered workgroup exchange");
        case Op::SPILL:
        case Op::RELOAD:        {
            read(args[0], 5);
            emit(MUL, 11, 5, 13);
            emit(ADD, 10, 3, 11);
            const auto offset = (nodes.size() + node.data_) * 4;
            if (node.op_ == Op::SPILL) {
                read(args[1], 6);
                emit(STORE32, 0, 10, 6, offset);
                continue;
            }
            emit(LOAD32, 12, 10, 0, offset);
            break;
        }
        case Op::TID:           write(pc, 0); continue;
        case Op::COUNT:         meta(12, 0); break;
        case Op::EXTENT:
        case Op::PADDED_EXTENT: meta(12, 1 + node.data_); break;
        case Op::PARAM:         meta(12, 5 + node.data_); break;
        case Op::ARRAY_FIELD:
        case Op::ARRAY_EXTENT:  {
            const auto field =
                node.op_ == Op::ARRAY_FIELD ? node.data_ : Detail::kViewExtent + node.data_;
            meta(12, Detail::ViewOffset(kernel, nodes[args[0]].data_, field));
            break;
        }
        case Op::TABLE_SIZE: meta(12, 6 + kernel.Parameters().size() + node.data_ * 2); break;
        case Op::READ_WORD:  {
            /*
             * Clamp to the table sentinel before forming the address.
             */
            const auto offset = 5 + kernel.Parameters().size() + node.data_ * 2;
            meta(6, offset);
            meta(7, offset + 1);
            read(args[1], 5);
            emit(MIN, 5, 5, 7);
            emit(ADD, 6, 6, 5);
            emit(MUL, 6, 6, 13);
            emit(ADD, 6, 6, 4);
            emit(LOAD32, 12, 6);
            break;
        }
        case Op::LOAD:
            address(nodes[args[0]].data_);
            emit(LOAD32, 12, 10);
            break;
        case Op::STORE:
            address(nodes[args[0]].data_);
            read(args[2], 6);
            emit(STORE32, 0, 10, 6);
            continue;
        case Op::ATOMIC: {
            /*
             * The recording already guards the index. All operations return
             * the original word, including compare-exchange failures.
             */
            address(kernel.Buffers().size() + nodes[args[0]].data_);
            read(args[2], 6);
            const auto kind = static_cast<AtomicOp>(node.data_);
            if (kind == AtomicOp::CAS) {
                read(args[3], 7);
                emit(MOVE, 12, 6);
                emit(ATOMIC_CAS32, 12, 10, 7);
            } else if (kind == AtomicOp::EXCHANGE) {
                emit(ATOMIC_EXCHANGE32, 12, 10, 6);
            } else if (kind == AtomicOp::ADD || kind == AtomicOp::SUB) {
                if (kind == AtomicOp::SUB) {
                    emit(NEG32, 6, 6);
                }
                emit(ATOMIC_ADD32, 12, 10, 6);
            } else {
                const auto retry = pc + 1;
                emit(ATOMIC_LOAD32, 12, 10);
                emit(LABEL, 0, 0, 0, retry);
                emit(MOVE, 7, 12);
                switch (kind) {
                case AtomicOp::MIN: emit(MIN, 8, 7, 6); break;
                case AtomicOp::MAX: emit(MAX, 8, 7, 6); break;
                case AtomicOp::AND: emit(AND32, 8, 7, 6); break;
                case AtomicOp::OR:  emit(OR32, 8, 7, 6); break;
                case AtomicOp::XOR: emit(XOR32, 8, 7, 6); break;
                default:            throw std::invalid_argument("Unknown atomic operation");
                }
                emit(ATOMIC_CAS32, 12, 10, 8);
                emit(NE32, 9, 7, 12);
                emit(JUMP_NONZERO, 0, 9, 0, retry);
            }
            break;
        }
        case Op::SIN:
            call(node.data_ == Detail::kPairedAngle ? &Math<Op::SIN, true> : &Math<Op::SIN>);
            break;
        case Op::COS:
            call(node.data_ == Detail::kPairedAngle ? &Math<Op::COS, true> : &Math<Op::COS>);
            break;
        case Op::TRUNC:   call(&Math<Op::TRUNC>); break;
        case Op::FLOOR:   call(&Math<Op::FLOOR>); break;
        case Op::CEIL:    call(&Math<Op::CEIL>); break;
        case Op::TAN:     call(&Math<Op::TAN>); break;
        case Op::ASIN:    call(&Math<Op::ASIN>); break;
        case Op::ACOS:    call(&Math<Op::ACOS>); break;
        case Op::ATAN:    call(&Math<Op::ATAN>); break;
        case Op::SINH:    call(&Math<Op::SINH>); break;
        case Op::COSH:    call(&Math<Op::COSH>); break;
        case Op::TANH:    call(&Math<Op::TANH>); break;
        case Op::ATAN2:   call(&Math<Op::ATAN2>); break;
        case Op::LOG10:   call(&Math<Op::LOG10>); break;
        case Op::ERF:     call(&Math<Op::ERF>); break;
        case Op::ERFC:    call(&Math<Op::ERFC>); break;
        case Op::ERFINV:  call(&Math<Op::ERFINV>); break;
        case Op::ERFCINV: call(&Math<Op::ERFCINV>); break;
        case Op::CBRT:    throw std::logic_error("Unlowered math operation");
        case Op::POW:     call(&Math<Op::POW>); break;
        case Op::EXP:     call(&Math<Op::EXP>); break;
        case Op::LOG:     call(&Math<Op::LOG>); break;
        case Op::LOG2:    call(&Math<Op::LOG2>); break;

        case Op::ADD: binary(integer ? ADD32 : F32_ADD); break;
        case Op::SUB: binary(integer ? SUB32 : F32_SUB); break;
        case Op::MUL: binary(integer ? MUL32 : F32_MUL); break;
        case Op::FMA:
            /*
             * The asm instruction consumes its destination as the addend.
             */
            read(args[2], 12);
            read(args[0], 5);
            read(args[1], 6);
            emit(F32_FMA, 12, 5, 6);
            break;
        case Op::DIV: binary(integer ? UDIV32 : F32_DIV); break;
        case Op::REM:
            binary(UREM32);
            emit(MOVE, 7, 6);
            emit(SELECT, 7, 12, 15);
            emit(MOVE, 12, 7);
            break;
        case Op::BIT_AND: binary(AND32); break;
        case Op::BIT_OR:  binary(OR32); break;
        case Op::BIT_XOR: binary(XOR32); break;
        case Op::SHL:     binary(SHL32); break;
        case Op::SHR:     binary(LSHR32); break;
        case Op::MIN:     binary(F32_MIN); break;
        case Op::MAX:     binary(F32_MAX); break;
        case Op::NEG:     unary(F32_NEG); break;
        case Op::ABS:     unary(F32_ABS); break;
        case Op::SQRT:    unary(F32_SQRT); break;
        case Op::CAST:    unary(F32_FROM_U32); break;
        case Op::TO_UINT: unary(F32_TO_U32); break;
        case Op::LT:      binary(nodes[args[0]].type_ == "u32" ? ULT32 : F32_LT); break;
        case Op::LE:      binary(nodes[args[0]].type_ == "u32" ? ULE32 : F32_LE); break;
        case Op::SELECT:
            read(args[0], 12);
            read(args[1], 5);
            read(args[2], 6);
            emit(SELECT, 12, 5, 6);
            break;
        case Op::ATOMIC_LOAD:
            address(kernel.Buffers().size() + nodes[args[0]].data_);
            emit(ATOMIC_LOAD32, 12, 10);
            break;
        case Op::AS_UINT:
        case Op::AS_FLOAT:
        case Op::GET:
        case Op::LOCAL:    read(args[0], 12); break;
        case Op::SET:
            read(args[1], 5);
            write(args[0], 5);
            continue;
        case Op::IF:
            read(args[0], 5);
            emit(JUMP_ZERO, 0, 5, 0, node.data_ + 1);
            continue;
        case Op::WHILE: emit(LABEL, 0, 0, 0, pc + 1); continue;
        case Op::TEST:
            read(args[0], 5);
            emit(JUMP_ZERO, 0, 5, 0, nodes[node.data_].data_ + 1);
            continue;
        case Op::LOOP:
            write(pc, 15);
            emit(LABEL, 0, 0, 0, pc + 1);
            continue;
        case Op::END: {
            /*
             * Label zero is the outer lane loop. Every structured region
             * uses its opening and closing instruction indices plus one.
             */
            const auto begin = node.data_;
            if (nodes[begin].op_ == Op::WHILE) {
                emit(JUMP, 0, 0, 0, begin + 1);
            } else if (nodes[begin].op_ == Op::LOOP) {
                read(begin, 5);
                emit(ADD32, 5, 5, 14);
                write(begin, 5);
                meta(6, 0);
                emit(ULT32, 7, 5, 6);
                emit(JUMP_NONZERO, 0, 7, 0, begin + 1);
            }
            emit(LABEL, 0, 0, 0, pc + 1);
            continue;
        }
        case Op::CALL: {
            /*
             * Pack up to three pairs into native 64-bit registers. The
             * fourth call register carries the elementary function code.
             */
            const auto op = static_cast<Op>(node.data_);
            emit(CONSTANT, 11, 0, 0, 32);
            for (std::uint8_t j = 0; j < 3; ++j) {
                const auto reg   = static_cast<std::uint8_t>(5 + j);
                const auto first = std::size_t{2} * j;
                if (first >= args.size()) {
                    emit(MOVE, reg, 15);
                    continue;
                }
                read(args[first], reg);
                read(args[first + 1], 10);
                emit(ADD32, reg, reg, 15);
                emit(SHL, 10, 10, 11);
                emit(OR, reg, reg, 10);
            }

            /*
             * Keep basic arithmetic in the generated instruction stream.
             * Elementary calls return both halves through one ABI result.
             */
            switch (op) {
            case Op::ADD:  emit(F64_ADD, 12, 5, 6); break;
            case Op::SUB:  emit(F64_SUB, 12, 5, 6); break;
            case Op::MUL:  emit(F64_MUL, 12, 5, 6); break;
            case Op::DIV:  emit(F64_DIV, 12, 5, 6); break;
            case Op::SQRT: emit(F64_SQRT, 12, 5); break;
            case Op::FMA:
                emit(MOVE, 12, 7);
                emit(F64_FMA, 12, 5, 6);
                break;
            default:
                emit(CONSTANT, 8, 0, 0, node.data_);
                emit(CONSTANT, 9, 0, 0, reinterpret_cast<Word>(&Detail::HostDouble));
                emit(CALL, 12, 5, 9);
                break;
            }

            /*
             * Preserve the logical u32 result slots even when an operand
             * fits in a physical register rather than the worker spill area.
             */
            emit(ADD32, 5, 12, 15);
            emit(LSHR, 6, 12, 11);
            write(pc + 1, 5);
            write(pc + 2, 6);
            pc += 2;
            continue;
        }
        case Op::RESOURCE:
        case Op::BLOCK_DIM:
        case Op::RESULT:    throw std::invalid_argument("Unlowered CPU JIT operation");
        }
        write(pc, 12);
    }

    /*
     * Return once for an entire nonempty worker range.
     */
    emit(ADD, 0, 0, 14);
    emit(ULT, 5, 0, 1);
    emit(JUMP_NONZERO, 0, 5, 0, 0);
    emit(RETURN);
    auto native = ASM::CompileFunction(code, ASM::Optimization::BALANCED);
    if (native.GetStatus() != ASM::Status::READY) {
        throw std::runtime_error(
            "asm failed to compile CPU kernel, status " +
            std::to_string(static_cast<int>(native.GetStatus())));
    }
    return native;
}

}  // namespace XOS::Parallix::CpuJit
