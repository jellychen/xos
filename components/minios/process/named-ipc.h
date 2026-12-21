/**
 * @file named-ipc.h
 * @brief Named shared memory and semaphore lifetimes in each mount view.
 */

#ifndef MINIOS_PROCESS_NAMED_IPC_H
#define MINIOS_PROCESS_NAMED_IPC_H

#include "abi/syscall.h"

namespace XOS::MiniOS::Detail {

struct Process;
struct Thread;

#if MINIOS_MODULE_named_semaphore
/**
 * @brief One semaphore mapping per process, with a local sem_open reference count.
 */
struct SemaphoreMapping {
    /**
     * @brief User virtual address of the shared semaphore.
     */
    uintptr_t address_;

    /**
     * @brief Physical frame retained by the mapping.
     */
    uintptr_t frame_;

    /**
     * @brief Number of outstanding references to this mapping.
     */
    unsigned references_;

    /**
     * @brief Next semaphore mapping in the process.
     */
    SemaphoreMapping* next_;
};

bool CopySemaphoreMappings(Process& child, const Process& source) noexcept;
void ForgetSemaphoreMappings(Process& process) noexcept;
#endif

int64_t DispatchNamedIpc(Thread& thread, Abi::Syscall call, const uint64_t* args) noexcept;
void    RemoveNamedIpc(unsigned root) noexcept;
}  // namespace XOS::MiniOS::Detail

#endif
