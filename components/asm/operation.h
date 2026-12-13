/**
 * @file operation.h
 * @brief Resolves complex instructions into direct callable helpers.
 */

#ifndef XOS_ASM_OPERATION_H
#define XOS_ASM_OPERATION_H

#include "instruction.h"

namespace XOS::ASM::Detail {

/**
 * @brief Helper ABI using a private frame, packed register indices and an immediate.
 */
using Operation = void(Word*, unsigned, Word) noexcept;

/**
 * @brief Resolves an opcode before native code emission.
 * @param opcode Validated instruction kind.
 * @return Stable process-local implementation address.
 */
[[nodiscard]] Operation* Resolve(Opcode opcode) noexcept;

/**
 * @brief Encodes the three register indices for the helper ABI.
 * @param instruction Validated instruction.
 * @return Packed register indices.
 */
[[nodiscard]] inline unsigned Pack(const Instruction& instruction) noexcept {
    return instruction.destination_ | (unsigned{instruction.left_} << 8) |
           (unsigned{instruction.right_} << 16);
}

}

#endif
