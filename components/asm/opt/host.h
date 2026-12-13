/**
 * @file host.h
 * @brief Recognizes direct forwarding of private typed entry arguments.
 */

#ifndef XOS_ASM_OPT_HOST_H
#define XOS_ASM_OPT_HOST_H

#include "../instruction.h"

#include <span>

namespace XOS::ASM::Detail {

/**
 * @brief Checks that the only argument work is an ordered copy into private scratch.
 * @param setup Complete instructions emitted for this argument list.
 * @param count Number of arguments to transfer.
 * @param offset Start of the destination array in words.
 * @return True when the input array can be borrowed by this call without copying.
 * @pre Only the typed translator may use this check. Its arrays are disjoint and its
 * adapter reads inputs by value. Arbitrary IR can have observable or aliased stores.
 */
[[nodiscard]] inline bool CanForwardInputs(
    std::span<const Instruction> setup,
    std::size_t                  count,
    std::size_t                  offset) noexcept {
    if (!count || setup.size() != count * 2) {
        return false;
    }
    /*
     * Reject permutations, conversions, branches and nested calls. The translator
     * owns the intermediate register and discards it after each store.
     */
    for (std::size_t i = 0; i < count; ++i) {
        const auto& load  = setup[2 * i];
        const auto& store = setup[2 * i + 1];
        if (load.opcode_ != Opcode::LOAD64 || load.left_ != 0 || load.value_ != i * sizeof(Word) ||
            store.opcode_ != Opcode::STORE64 || store.left_ != 1 ||
            store.right_ != load.destination_ || store.value_ != (offset + i) * sizeof(Word)) {
            return false;
        }
    }
    return true;
}

}

#endif
