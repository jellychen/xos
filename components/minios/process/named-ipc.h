/**
 * @file named-ipc.h
 * @brief CPU 0 owns name publication, unlink and message transfers.
 */
#ifndef MINIOS_PROCESS_NAMED_IPC_H
#define MINIOS_PROCESS_NAMED_IPC_H

#include "abi/syscall.h"

namespace XOS::MiniOS::Detail {

struct Process;
struct OpenDescription;
struct WaitQueue;

/** @brief One semaphore mapping per process, with a local sem_open reference count. */
struct SemaphoreMapping {
    uintptr_t address_;
    uintptr_t frame_;
    unsigned references_;
    SemaphoreMapping* next_;
};

int64_t DispatchNamedIpc(Process& process, Abi::Syscall call, const uint64_t* args) noexcept;
bool CopySemaphoreMappings(Process& child, const Process& source) noexcept;
void ForgetSemaphoreMappings(Process& process) noexcept;
void RemoveNamedIpc(unsigned root) noexcept;
uint16_t MessageEvents(const OpenDescription& description) noexcept;
WaitQueue& MessageWaiters(OpenDescription& description) noexcept;

}  // namespace XOS::MiniOS::Detail
#endif
