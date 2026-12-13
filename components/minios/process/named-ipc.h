/**
 * @file named-ipc.h
 * @brief CPU 0 owns name publication, unlink and message transfers.
 */

#ifndef MINIOS_PROCESS_NAMED_IPC_H
#define MINIOS_PROCESS_NAMED_IPC_H

#include "abi/syscall.h"

namespace XOS::MiniOS::Detail {

struct Process;
struct Thread;
struct OpenDescription;
struct WaitQueue;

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

int64_t  DispatchNamedIpc(Thread& thread, Abi::Syscall call, const uint64_t* args) noexcept;
bool     CopySemaphoreMappings(Process& child, const Process& source) noexcept;
void     ForgetSemaphoreMappings(Process& process) noexcept;
void     RemoveNamedIpc(unsigned root) noexcept;
uint16_t MessageEvents(const OpenDescription& description) noexcept;
void SignalMessageArrival(Thread& sender, Process& owner, unsigned number, uint64_t value) noexcept;
void CloseMessageDescriptor(Process& process, unsigned fd, OpenDescription& file) noexcept;
WaitQueue& MessageWaiters(OpenDescription& description) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
