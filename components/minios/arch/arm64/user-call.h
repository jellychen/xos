/**
 * @file user-call.h
 * @brief Native AArch64 userspace system call entry.
 */

#ifndef MINIOS_ARCH_ARM64_USER_CALL_H
#define MINIOS_ARCH_ARM64_USER_CALL_H

#include "abi/syscall.h"

namespace XOS::MiniOS::User {

/**
 * @brief Calls the MiniOS SVC entry with up to six arguments.
 * @param call System call number.
 * @param first Argument routed through x0.
 * @param second Argument routed through x1.
 * @param third Argument routed through x2.
 * @param fourth Argument routed through x3.
 * @param fifth Argument routed through x4.
 * @param sixth Argument routed through x5.
 * @return Signed kernel result.
 */
inline int64_t Invoke(
    Abi::Syscall call,
    uint64_t     first  = 0,
    uint64_t     second = 0,
    uint64_t     third  = 0,
    uint64_t     fourth = 0,
    uint64_t     fifth  = 0,
    uint64_t     sixth  = 0) noexcept {
    register uint64_t reg0 asm("x0")   = first;
    register uint64_t reg1 asm("x1")   = second;
    register uint64_t reg2 asm("x2")   = third;
    register uint64_t reg3 asm("x3")   = fourth;
    register uint64_t reg4 asm("x4")   = fifth;
    register uint64_t reg5 asm("x5")   = sixth;
    register uint64_t number asm("x8") = static_cast<uint64_t>(call);
    asm volatile("svc #0"
                 : "+r"(reg0)
                 : "r"(reg1), "r"(reg2), "r"(reg3), "r"(reg4), "r"(reg5), "r"(number)
                 : "memory");
    return static_cast<int64_t>(reg0);
}

}  // namespace XOS::MiniOS::User

#endif
