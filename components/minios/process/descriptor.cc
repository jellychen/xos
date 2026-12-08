/**
 * @file descriptor.cc
 * @brief POSIX descriptor sharing, duplication and inheritance.
 */

#include "process/descriptor.h"

#include "abi/file.h"
#include "abi/syscall.h"
#include "process/io-wait.h"
#include "process/pipe.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {
namespace {

// The console resources live for the boot session, regardless of their reference counts.
constinit OpenDescription g_input{DescriptorKind::CONSOLE_IN, 0, nullptr, Abi::kReadOnly};
constinit OpenDescription g_output{DescriptorKind::CONSOLE_OUT, 0, nullptr, Abi::kWriteOnly};

/**
 * @brief Releases a slot and wakes direct pipe callers using that specific descriptor.
 * @param process Owner of the descriptor slot.
 * @param fd Slot index within the descriptor table.
 * @return True if a generic resource lost its last descriptor.
 */
bool ReleaseDescriptor(Process& process, unsigned fd) noexcept {
    Descriptor&      slot        = process.descriptors_[fd];
    OpenDescription* description = slot.Get();
    WaitQueue*     pipe        = description == nullptr ? nullptr : PipeWaitQueue(*description);
    if (pipe != nullptr) {
        WakeIoWaiters(*pipe, &process, fd);
    }
    return slot.Reset() && pipe == nullptr;
}

}  // namespace

/**
 * @brief Returns the shared description, or null for an empty slot.
 */
OpenDescription* Descriptor::Get() const noexcept {
    return description_;
}

/**
 * @brief Returns the flags of this descriptor only.
 */
unsigned Descriptor::Flags() const noexcept {
    return flags_;
}

/**
 * @brief Sets slot-specific flags without changing the shared resource.
 * @param flags Supported descriptor flags.
 */
void Descriptor::SetFlags(unsigned flags) noexcept {
    flags_ = flags;
}

/**
 * @brief Installs an acquired reference in this empty slot.
 * @param description Open description to retain.
 * @param flags Per-descriptor flags.
 */
void Descriptor::Attach(OpenDescription& description, unsigned flags) noexcept {
    ++description.references_;
    description_ = &description;
    flags_       = flags;
}

/**
 * @brief Releases the stored reference when present.
 * @return True when the description lost its final reference.
 */
bool Descriptor::Reset() noexcept {
    if (description_ == nullptr) {
        return false;
    }
    OpenDescription& description = *description_;
    description_                 = nullptr;
    flags_                       = 0;
    const bool last = --description.references_ == 0;
    if (last && description.release_ != nullptr) {
        description.release_(description);
    }
    return last;
}

/**
 * @brief Checks that the descriptor number names a populated slot.
 * @param process Calling process.
 * @param fd User descriptor number.
 * @return Borrowed slot or null.
 */
Descriptor* ResolveDescriptor(Process& process, uint64_t fd) noexcept {
    if (fd >= kDescriptorCount || process.descriptors_[fd].Get() == nullptr) {
        return nullptr;
    }
    return &process.descriptors_[fd];
}

/**
 * @brief Returns the dispatch kind of an occupied descriptor.
 * @param process Calling process.
 * @param fd User descriptor number.
 * @return Kind, or FREE when no resource is assigned.
 */
DescriptorKind GetDescriptor(const Process& process, uint64_t fd) noexcept {
    const OpenDescription* description =
        fd < kDescriptorCount ? process.descriptors_[fd].Get() : nullptr;
    return description == nullptr ? DescriptorKind::FREE : description->kind_;
}

/**
 * @brief Retains an open description at the first free descriptor number.
 * @param process Descriptor owner.
 * @param description Resource to retain.
 * @param flags Per-slot flags.
 * @param minimum Lowest allowed descriptor number.
 * @return New descriptor or a negative error.
 */
int ClaimDescriptor(
    Process&         process,
    OpenDescription& description,
    unsigned         flags,
    unsigned         minimum) noexcept {
    for (unsigned index = minimum; index < kDescriptorCount; ++index) {
        Descriptor& slot = process.descriptors_[index];
        if (slot.Get() == nullptr) {
            slot.Attach(description, flags);
            return static_cast<int>(index);
        }
    }
    return -Abi::kFileLimit;
}

/**
 * @brief Clears the chosen descriptor and notifies blocked readers or writers.
 * @param process Descriptor owner.
 * @param fd Candidate user descriptor number.
 * @return Zero on close, or EBADF for an invalid descriptor.
 */
int CloseDescriptor(Process& process, uint64_t fd) noexcept {
    if (ResolveDescriptor(process, fd) == nullptr) {
        return -Abi::kBadDescriptor;
    }
    if (ReleaseDescriptor(process, fd)) {
        WakeIo();
    } else {
        WakeIo(&process);
    }
    return 0;
}

/**
 * @brief Atomically replaces target with an alias of source.
 * @param process Descriptor owner.
 * @param source Existing descriptor.
 * @param target Destination slot.
 * @return Target or a negative error.
 */
int CopyDescriptor(Process& process, uint64_t source, uint64_t target) noexcept {
    Descriptor* existing = ResolveDescriptor(process, source);
    if (existing == nullptr || target >= kDescriptorCount) {
        return -Abi::kBadDescriptor;
    }
    if (source != target) {
        OpenDescription& description = *existing->Get();
        Descriptor&      slot        = process.descriptors_[target];
        const bool       last        = ReleaseDescriptor(process, target);
        slot.Attach(description, 0);
        if (last) {
            WakeIo();
        } else {
            WakeIo(&process);
        }
    }
    return static_cast<int>(target);
}

/**
 * @brief Shares the parent's open descriptions, or installs the initial console descriptors.
 * @param process New process with no open descriptors.
 * @param parent Parent process, or null on kernel launch.
 */
void InitializeDescriptors(Process& process, const Process* parent) noexcept {
    if (parent == nullptr) {
        if (g_input.references_ == 0) {
            g_input.status_ = Abi::kReadOnly;
        }
        if (g_output.references_ == 0) {
            g_output.status_ = Abi::kWriteOnly;
        }
        process.descriptors_[0].Attach(g_input, 0);
        process.descriptors_[1].Attach(g_output, 0);
        process.descriptors_[2].Attach(g_output, 0);
        return;
    }
    for (unsigned index = 0; index < kDescriptorCount; ++index) {
        const Descriptor& source = parent->descriptors_[index];
        if (OpenDescription* description = source.Get(); description != nullptr) {
            process.descriptors_[index].Attach(*description, source.Flags());
        }
    }
}

/**
 * @brief Closes inherited slots or all slots on process exit.
 * @param process Descriptor owner.
 * @param onlyExec True to preserve descriptors without FD_CLOEXEC.
 */
void CloseDescriptors(Process& process, bool onlyExec) noexcept {
    bool closed = false;
    bool last   = false;
    for (unsigned fd = 0; fd < kDescriptorCount; ++fd) {
        Descriptor& slot = process.descriptors_[fd];
        if (slot.Get() != nullptr && (!onlyExec || (slot.Flags() & Abi::kCloseOnExec) != 0)) {
            closed = true;
            last |= ReleaseDescriptor(process, fd);
        }
    }
    if (last) {
        WakeIo();
    } else if (closed) {
        WakeIo(&process);
    }
}

}  // namespace XOS::MiniOS::Detail
