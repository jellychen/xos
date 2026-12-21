/**
 * @file named-ipc.cc
 * @brief Named shared memory and semaphore mappings.
 */

#include "process/named-ipc.h"

#if MINIOS_MODULE_named_semaphore
#include "process/semaphore-names.h"
#endif

#include "process/message-queue.h"
#include "fs/file-system.h"
#include "arch/arm64/physical-pages.h"
#include "kernel/frame-allocator.h"
#include "process/task.h"
#include "process/thread.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;
#if MINIOS_MODULE_named_semaphore
/**
 * @brief Allocates and initializes a shared counting semaphore for one name.
 * @param initial Validated token count.
 * @return Owned physical frame or zero when memory is exhausted.
 */
uintptr_t CreateSemaphoreFrame(unsigned initial) noexcept {
    const uintptr_t frame = ClaimPhysicalPage();
    if (frame) {
        auto* storage = reinterpret_cast<sem_t*>(frame);
        __builtin_memset(storage, 0, kPageSize);
        InitializeSemaphore(*storage, true, initial);
    }
    return frame;
}

constinit SemaphoreNames<uintptr_t, CreateSemaphoreFrame, ReleasePhysicalPage> g_semaphores;
constinit KernelObjectPool<SemaphoreMapping>                                   g_mappings;
#endif

#if MINIOS_MODULE_named_memory || MINIOS_MODULE_named_semaphore
/**
 * @brief Checks one slash-prefixed object name in the caller's address space.
 * @param process Caller and ABI selector.
 * @param address User name address.
 * @param name Kernel copy including the leading slash.
 * @return Zero or negative errno.
 */
int ReadName(Process& process, uintptr_t address, char (&name)[64]) noexcept {
    /*
     * The compatibility ABI supplies names without a leading slash.
     */
    const unsigned prefix = process.compat_abi_ ? 1 : 0;
    name[0]               = '/';
    for (unsigned i = prefix; i < sizeof(name); ++i) {
        if (!process.space_.Read(name + i, address + (i - prefix), 1)) {
            return -kFault;
        }
        if (!name[i]) {
            return i > 1 ? 0 : -kInvalid;
        }
        if ((name[i] == '/') != (i == 0)) {
            return -kInvalid;
        }
    }
    return -kNameTooLong;
}

#endif
#if MINIOS_MODULE_named_semaphore
/**
 * @brief Maps an existing frame or reuses its live mapping in this process.
 */
int64_t OpenSemaphore(Process& process, uintptr_t frame) noexcept {
    for (auto* alias = process.semaphores_; alias; alias = alias->next_) {
        if (alias->frame_ == frame && process.space_.SharedByte(alias->address_) == frame) {
            if (alias->references_ == UINT32_MAX) {
                return -kFileLimit;
            }
            ++alias->references_;
            return alias->address_;
        }
    }
    auto* alias = g_mappings.Create();
    if (!alias) {
        return -kNoMemory;
    }

    const uintptr_t address = process.space_.FindFree(1);
    if (!address || !process.space_.MapSharedFrame(address, frame)) {
        g_mappings.Destroy(*alias);
        return -kNoMemory;
    }
    *alias              = {address, frame, 1, process.semaphores_};
    process.semaphores_ = alias;
    return address;
}

/**
 * @brief Removes a mapping only after the process closes its final alias.
 * @param process Owner of the mapping.
 * @param address Address returned by a successful semaphore open.
 * @return Zero or a negative error for an unknown alias.
 */
int CloseSemaphore(Process& process, uintptr_t address) noexcept {
    for (auto** link = &process.semaphores_; *link; link = &(*link)->next_) {
        auto& alias = **link;
        if (alias.address_ != address || process.space_.SharedByte(address) != alias.frame_) {
            continue;
        }
        if (!--alias.references_) {
            process.space_.Unmap(address, 1);
            *link = alias.next_;
            g_mappings.Destroy(alias);
        }
        return 0;
    }

    return -kInvalid;
}

#endif

}  // namespace

void RemoveNamedIpc(unsigned root) noexcept {
    static_cast<void>(root);
#if MINIOS_MODULE_named_semaphore
    g_semaphores.Remove(root);
#endif
#if MINIOS_MODULE_named_memory
    RemoveSharedMemory(root);
#endif
#if MINIOS_MODULE_mqueue
    RemoveMessageQueues(root);
#endif
}

#if MINIOS_MODULE_named_semaphore
void ForgetSemaphoreMappings(Process& process) noexcept {
    while (auto* alias = process.semaphores_) {
        process.semaphores_ = alias->next_;
        g_mappings.Destroy(*alias);
    }
}

bool CopySemaphoreMappings(Process& child, const Process& source) noexcept {
    for (auto* alias = source.semaphores_; alias; alias = alias->next_) {
        auto* entry = g_mappings.Create();
        if (!entry) {
            ForgetSemaphoreMappings(child);
            return false;
        }
        *entry            = *alias;
        entry->next_      = child.semaphores_;
        child.semaphores_ = entry;
    }
    return true;
}

#endif

int64_t DispatchNamedIpc(Thread& thread, Abi::Syscall call, const uint64_t* args) noexcept {
    using namespace Abi;
    [[maybe_unused]] Process& process = *thread.process_;
    static_cast<void>(args);
    if (call == Syscall::SHM_OPEN || call == Syscall::SHM_UNLINK) {
#if MINIOS_MODULE_named_memory
        char name[64];
        if (int error = ReadName(process, args[0], name)) {
            return error;
        }

        return AccessSharedMemory(process, name, args[1], args[2], call == Syscall::SHM_UNLINK);
#else
        return -kNotImplemented;
#endif
    }
#if MINIOS_MODULE_named_semaphore
    if (call == Syscall::SEM_CLOSE) {
        return CloseSemaphore(process, args[0]);
    }
    if (call == Syscall::SEM_OPEN || call == Syscall::SEM_UNLINK) {
        char name[64];
        if (const int error = ReadName(process, args[0], name)) {
            return error;
        }
        return g_semaphores.Access(
            process.mount_root_,
            name,
            args[1],
            args[2],
            call == Syscall::SEM_UNLINK,
            [&](uintptr_t frame) { return OpenSemaphore(process, frame); });
    }
#endif
    return -kNotImplemented;
}

}  // namespace XOS::MiniOS::Detail
