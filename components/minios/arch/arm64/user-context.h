/**
 * @file user-context.h
 * @brief Saved integer state for an AArch64 EL0 thread.
 */

#ifndef MINIOS_ARCH_ARM64_USER_CONTEXT_H
#define MINIOS_ARCH_ARM64_USER_CONTEXT_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Layout shared with the EL0 entry and exception assembly.
 */
struct alignas(16) UserContext {
    /**
     * @brief General registers x0 through x30.
     */
    uint64_t registers_[31];
    /**
     * @brief SP_EL0.
     */
    uint64_t stack_;
    /**
     * @brief ELR_EL1.
     */
    uint64_t pc_;
    /**
     * @brief SPSR_EL1.
     */
    uint64_t status_;
    /**
     * @brief TPIDR_EL0.
     */
    uint64_t tls_;
};

static_assert(offsetof(UserContext, stack_) == 248);
static_assert(offsetof(UserContext, pc_) == 256);
static_assert(offsetof(UserContext, tls_) == 272);
static_assert(sizeof(UserContext) == 288);

}  // namespace XOS::MiniOS::Detail

/**
 * @brief Runs a saved user context until the scheduler returns to its caller.
 * @param frame Initial user context with its address space already selected.
 */
extern "C" void MiniOSEnterUser(const XOS::MiniOS::Detail::UserContext* frame) noexcept;

/**
 * @brief Handles a user trap and chooses the context for exception return.
 * @param frame Integer state saved on the kernel stack.
 * @param irq True for an IRQ and false for a synchronous exception.
 * @return Next context, or null to return to the kernel caller of MiniOSEnterUser().
 */
extern "C" const XOS::MiniOS::Detail::UserContext* MiniOSUserTrap(
    const XOS::MiniOS::Detail::UserContext* frame,
    bool                                    irq) noexcept;

#endif
