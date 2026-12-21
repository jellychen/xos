/**
 * @file foreground-call.h
 * @brief Native console and exit syscall gate used by foreground executables.
 */

#ifndef MINIOS_USER_FOREGROUND_CALL_H
#define MINIOS_USER_FOREGROUND_CALL_H

#include "abi/syscall.h"

namespace XOS::MiniOS::User {

/**
 * @brief Enters the platform syscall gate with the native syscall selectors.
 * @param call Shared MiniOS syscall number.
 * @param first First argument.
 * @param second Second argument.
 * @param third Third argument.
 * @return Native syscall result.
 */
inline intptr_t InvokeForeground(
    XOS::MiniOS::Abi::Syscall call,
    uintptr_t                 first,
    uintptr_t                 second,
    uintptr_t                 third) noexcept {
    auto result = static_cast<uintptr_t>(call);
#if defined(__x86_64__)
    asm volatile("int $0x80" : "+a"(result) : "D"(first), "S"(second), "d"(third) : "memory");
#elif defined(__i386__)
    asm volatile("int $0x80" : "+a"(result) : "b"(first), "c"(second), "d"(third) : "memory");
#elif defined(__arm__)
    register uintptr_t r0 asm("r0")      = first;
    register uintptr_t r1 asm("r1")      = second;
    register uintptr_t r2 asm("r2")      = third;
    register uintptr_t number asm("r12") = result;
    asm volatile("svc #0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(number) : "memory");
    result = r0;
#elif defined(__riscv)
    register uintptr_t a0 asm("a0") = first;
    register uintptr_t a1 asm("a1") = second;
    register uintptr_t a2 asm("a2") = third;
    register uintptr_t a7 asm("a7") = result;
    asm volatile("ecall" : "+r"(a0) : "r"(a1), "r"(a2), "r"(a7) : "memory");
    result = a0;
#elif defined(__mips__)
    register uintptr_t a0 asm("$4") = first;
    register uintptr_t a1 asm("$5") = second;
    register uintptr_t a2 asm("$6") = third;
    register uintptr_t v0 asm("$2") = result;
    asm volatile("syscall" : "+r"(v0) : "r"(a0), "r"(a1), "r"(a2) : "memory");
    result = v0;
#endif
    return static_cast<intptr_t>(result);
}

#if defined(MINIOS_FOREGROUND_SMP)
/**
 * @brief Read the processor identity without entering the scheduler.
 * @return Logical CPU running the calling thread at the instant of the read.
 */
[[nodiscard]] inline unsigned ForegroundCpu() noexcept {
#if defined(__i386__) || defined(__x86_64__)
    unsigned leaf = 1, id, ecx, edx;
    asm volatile("cpuid" : "+a"(leaf), "=b"(id), "=c"(ecx), "=d"(edx));
    return id >> 24;
#elif defined(__riscv)
    uintptr_t cpu;
    asm volatile("mv %0, tp" : "=r"(cpu));
    return static_cast<unsigned>(cpu);
#elif defined(__mips__)
    unsigned cpu;
    asm volatile("rdhwr %0, $0" : "=r"(cpu));
    return cpu;
#else
    unsigned cpu;
    asm volatile("mrc p15, 0, %0, c13, c0, 3" : "=r"(cpu));
    return cpu;
#endif
}
#endif

}  // namespace XOS::MiniOS::User

#endif
