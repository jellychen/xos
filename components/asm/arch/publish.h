/**
 * @file publish.h
 * @brief Assembles native instructions into a single instruction stream.
 */

#ifndef XOS_ASM_ARCH_PUBLISH_H
#define XOS_ASM_ARCH_PUBLISH_H

#include "../asm.h"

#include <cstring>

namespace XOS::ASM::Detail {

/**
 * @brief Writes optional entry words, a repeated operation and a single return.
 * @param operations Validated instruction sequence.
 * @param output Scratch buffer sized by Compile.
 * @param opcodes Host encodings in public enum order.
 * @param ending Return sequence including any required result extension.
 * @param entry Optional landing pad and argument setup.
 * @param operand Optional operand bytes following each opcode.
 * @return View of the initialized bytes, valid while output is unchanged.
 */
template <typename Word, std::size_t Count>
[[nodiscard]] std::span<const std::uint8_t> WriteInstructions(
    std::span<const Op> operations,
    std::uint8_t*       output,
    const Word (&opcodes)[Count],
    std::span<const std::type_identity_t<Word>> ending,
    std::span<const std::type_identity_t<Word>> entry   = {},
    std::span<const std::type_identity_t<Word>> operand = {}) noexcept {
    static_assert(Count == static_cast<std::size_t>(Op::XOR) + 1);

    /*
     * Advance only over initialized bytes. Empty spans may have null data.
     */
    if (entry.size_bytes() + ending.size_bytes() > 16 || sizeof(Word) + operand.size_bytes() > 4) {
        return {};
    }

    /*
     * The checked frame and instruction widths match the scratch space budget.
     */
    auto* cursor = output;
    if (!entry.empty()) {
        std::memcpy(cursor, entry.data(), entry.size_bytes());
        cursor += entry.size_bytes();
    }
    for (auto operation : operations) {
        std::memcpy(cursor, &opcodes[static_cast<std::size_t>(operation)], sizeof(Word));
        cursor += sizeof(Word);
        if (!operand.empty()) {
            std::memcpy(cursor, operand.data(), operand.size_bytes());
            cursor += operand.size_bytes();
        }
    }
    std::memcpy(cursor, ending.data(), ending.size_bytes());
    return {output, static_cast<std::size_t>(cursor - output) + ending.size_bytes()};
}
}

#endif
