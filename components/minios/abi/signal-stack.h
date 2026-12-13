/**
 * @file signal-stack.h
 * @brief Compatibility AArch64 and native POSIX alternate signal stack ABI.
 */

#ifndef MINIOS_ABI_SIGNAL_STACK_H
#define MINIOS_ABI_SIGNAL_STACK_H

#include <stdint.h>

namespace XOS::MiniOS::Abi {

constexpr uint32_t kOnSignalStack      = 1;
constexpr uint32_t kDisableSignalStack = 2;
constexpr uint64_t kMinimumSignalStack = 5120;

/**
 * @brief User alternate stack layout corresponding to stack_t.
 */
struct SignalStack {
    /**
     * @brief Lowest byte of the user stack.
     */
    uint64_t address_;

    /**
     * @brief SS_DISABLE, SS_ONSTACK or zero.
     */
    uint32_t flags_;

    /**
     * @brief Reserved layout padding.
     */
    uint32_t padding_;

    /**
     * @brief Writable stack capacity in bytes.
     */
    uint64_t size_;
};

static_assert(sizeof(SignalStack) == 24);

}  // namespace XOS::MiniOS::Abi

#endif
