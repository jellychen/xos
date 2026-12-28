/**
 * @file operands.h
 * @brief Encodes AMD64 register pairs and scalar memory operands for short functions.
 */

#ifndef XOS_ASM_ARCH_X86_64_OPERANDS_H
#define XOS_ASM_ARCH_X86_64_OPERANDS_H

#include "../x86/sse2.h"

namespace XOS::ASM::Detail {

namespace Amd64 {

/**
 * @brief Reserves a short forward branch in a private AMD64 instruction sequence.
 * @param out Native stream receiving the branch and a placeholder displacement.
 * @param opcode Short jump opcode including its condition.
 * @return Byte offset immediately after the placeholder.
 */
[[nodiscard]] inline std::size_t Jump(Buffer& out, std::uint8_t opcode) noexcept {
    out.Bytes({opcode, 0});
    return out.size_;
}

/**
 * @brief Binds a short forward jump to the current instruction boundary.
 * @param out Same private stream used for the jump, invalidated on overflow.
 * @param next Byte offset returned by Jump for this branch.
 */
inline void Bind(Buffer& out, std::size_t next) noexcept {
    const auto distance = out.size_ - next;
    if (distance > 127) {
        out.valid_ = false;
    } else if (out.data_ && next <= out.capacity_) {
        out.data_[next - 1] = static_cast<std::uint8_t>(distance);
    }
}

}

/**
 * @brief Emits a two-register instruction with the required REX bits.
 * @param out Native stream.
 * @param op Instruction byte, including the escaped IMUL opcode.
 * @param reg ModRM register field.
 * @param rm ModRM register operand.
 * @param wide Set REX.W for full-word operations.
 */
inline void Pair(Buffer& out, unsigned op, unsigned reg, unsigned rm, bool wide = true) noexcept {
    if (op == 0x89 && reg == rm) {
        return;
    }
    out.Put(static_cast<std::uint8_t>((wide ? 0x48 : 0x40) | ((reg >> 3) << 2) | (rm >> 3)));
    if (op == 0xaf) {
        out.Bytes({0x0f});
    }
    out.Bytes(
        {static_cast<std::uint8_t>(op),
         static_cast<std::uint8_t>(0xc0 | ((reg & 7) << 3) | (rm & 7))});
}

/**
 * @brief Emits an AMD64 scalar access through one volatile base register.
 * @param out Native stream.
 * @param ins Operation and byte displacement.
 * @param base Physical base register.
 * @param data Physical source of a store or destination of a load.
 * @return False if a general address calculation or a different operation is required.
 */
inline bool Memory(Buffer& out, const Instruction& ins, unsigned base, unsigned data) noexcept {
    using enum Opcode;

    /*
     * The leaf register set excludes RSP, RBP, R12 and R13. Reject them explicitly
     * before emitting ModRM without a SIB byte or a mandatory displacement.
     */
    if ((base & 7) == 4 || (base & 7) == 5 || ins.value_ > 0x7fffffff) {
        return false;
    }
    std::uint8_t opcode = 0;
    bool         wide   = false;
    bool         escape = false;
    switch (ins.opcode_) {
    case LOAD8:
        opcode = 0xb6;
        escape = true;
        break;
    case LOAD16:
        opcode = 0xb7;
        escape = true;
        break;
    case LOAD_S8:
        opcode = 0xbe;
        wide = escape = true;
        break;
    case LOAD_S16:
        opcode = 0xbf;
        wide = escape = true;
        break;
    case LOAD_S32:
        opcode = 0x63;
        wide   = true;
        break;
    case LOAD32: opcode = 0x8b; break;
    case LOAD64:
        opcode = 0x8b;
        wide   = true;
        break;
    case STORE8: opcode = 0x88; break;
    case STORE16:
        out.Bytes({0x66});
        opcode = 0x89;
        break;
    case STORE32: opcode = 0x89; break;
    case STORE64:
        opcode = 0x89;
        wide   = true;
        break;
    default: return false;
    }

    /*
     * Always include REX so a byte store from RDI or RSI uses DIL or SIL.
     */
    out.Put(static_cast<std::uint8_t>((wide ? 0x48 : 0x40) | ((data >> 3) << 2) | (base >> 3)));
    if (escape) {
        out.Bytes({0x0f});
    }
    out.Put(opcode);
    const unsigned mode = !ins.value_ ? 0 : ins.value_ <= 127 ? 0x40 : 0x80;
    out.Put(static_cast<std::uint8_t>(mode | ((data & 7) << 3) | (base & 7)));
    if (mode == 0x40) {
        out.Put(static_cast<std::uint8_t>(ins.value_));
    } else if (mode) {
        out.Put(static_cast<std::uint32_t>(ins.value_));
    }
    return true;
}

}

#endif
