/**
 * @file descriptor.h
 * @brief Process descriptor flags and shared open-description lifetime.
 */

#ifndef MINIOS_PROCESS_DESCRIPTOR_H
#define MINIOS_PROCESS_DESCRIPTOR_H

#include "abi/file.h"
#include "abi/poll.h"

#include <stdint.h>

namespace XOS::MiniOS::Detail {

struct Process;
struct Watch;

constexpr unsigned kDefaultDescriptors = Abi::kInitialDescriptorLimit;
constexpr unsigned kDescriptorCount    = Abi::kDescriptorCapacity;

/**
 * @brief Kernel resource referenced by an open file descriptor.
 */
enum class DescriptorKind {
    /**
     * @brief Descriptor number has no resource.
     */
    FREE,

    /**
     * @brief Serial input.
     */
    CONSOLE_IN,

    /**
     * @brief Serial output.
     */
    CONSOLE_OUT,

    /**
     * @brief Regular file or directory.
     */
    FILE,

    /**
     * @brief UDP socket.
     */
    SOCKET,

    /**
     * @brief TCP socket.
     */
    STREAM,

    /**
     * @brief Local endpoint including pathname listeners and connected pairs.
     */
    LOCAL_SOCKET,

    /**
     * @brief Anonymous pipe read end.
     */
    PIPE_READ,

    /**
     * @brief Anonymous pipe write end.
     */
    PIPE_WRITE,

    /**
     * @brief Unix98 pseudoterminal master.
     */
    PTY_MASTER,

    /**
     * @brief Unix98 pseudoterminal slave.
     */
    PTY_SLAVE,
    EVENT,
    TIMER,
    EPOLL,
    RING,
    KQUEUE,
    MESSAGE_QUEUE,

    /**
     * @brief Existing file on directly addressed removable storage.
     */
    MEDIA,
};

/**
 * @brief Common lifetime held by every alias of an open kernel object.
 */
struct OpenDescription {
    /**
     * @brief Resource dispatch category.
     */
    DescriptorKind kind_;

    /**
     * @brief Number of occupied descriptor slots and retained in-flight rights.
     */
    unsigned references_;

    /**
     * @brief Final close hook, or null.
     */
    void (*release_)(OpenDescription&) noexcept;

    /**
     * @brief Access mode and file status flags shared by all aliases.
     */
    unsigned status_ = 0;

    /**
     * @brief Weak epoll subscriptions, detached before final release.
     */
    struct Watch* observers_ = nullptr;

    /**
     * @brief Reverse links for descriptor-backed kqueue subscriptions.
     */
    struct Knote* notes_ = nullptr;

    /**
     * @brief Allocated only while asynchronous operations await this description.
     */
    struct RingSource* ring_source_ = nullptr;

    /**
     * @brief Waiting chain members invalidated on the last close.
     */
    struct RingLink* ring_links_ = nullptr;

    /**
     * @brief Checks whether a direct transfer needs to publish readiness changes.
     */
    bool Watched() const noexcept {
        return observers_ || notes_ || ring_source_;
    }
};

/**
 * @brief One slot referencing an open description, with independent descriptor flags.
 */
class Descriptor {
public:

    /**
     * @brief Borrows the slot's resource.
     * @return Current resource or null for an empty slot.
     */
    [[nodiscard]] OpenDescription* Get() const noexcept;

    /**
     * @brief Reads the per-descriptor flags.
     * @return Flags such as FD_CLOEXEC.
     */
    [[nodiscard]] unsigned Flags() const noexcept;

    /**
     * @brief Replaces the per-descriptor flags.
     * @param flags Supported descriptor flags.
     */
    void SetFlags(unsigned flags) noexcept;

private:

    friend class DescriptorTable;
    friend class Ring;
    friend struct LocalRight;

    /**
     * @brief Installs a resource in an empty slot and acquires a reference.
     * @param description Resource opened or inherited by this slot.
     * @param flags Initial per-descriptor flags.
     */
    void Attach(OpenDescription& description, unsigned flags) noexcept;

    /**
     * @brief Drops this slot and releases the resource when it loses its last reference.
     * @return True when the resource lost its last reference.
     */
    bool Reset() noexcept;

    /**
     * @brief Shared resource, or null.
     */
    OpenDescription* description_;

    /**
     * @brief Per-slot flags.
     */
    unsigned flags_;
};

/**
 * @brief Resolves a descriptor number without changing its references.
 * @param process Descriptor owner.
 * @param fd Candidate user descriptor number.
 * @return Borrowed slot or null if the number is invalid or closed.
 */
[[nodiscard]] Descriptor* ResolveDescriptor(Process& process, uint64_t fd) noexcept;

/**
 * @brief Resolves only the resource kind of an open descriptor.
 * @param process Descriptor owner.
 * @param fd Candidate user descriptor number.
 * @return Kind, or FREE if the number is invalid or closed.
 */
[[nodiscard]] DescriptorKind GetDescriptor(const Process& process, uint64_t fd) noexcept;

/**
 * @brief Installs a resource at the lowest available number.
 * @param process Descriptor owner.
 * @param description Open description to retain.
 * @param flags Slot-specific flags, defaulting to zero.
 * @param minimum Lowest acceptable descriptor number.
 * @return New descriptor number or a negative error.
 */
[[nodiscard]] int ClaimDescriptor(
    Process&         process,
    OpenDescription& description,
    unsigned         flags   = 0,
    unsigned         minimum = 0) noexcept;

/**
 * @brief Closes an existing descriptor.
 * @param process Descriptor owner.
 * @param fd Candidate descriptor number.
 * @return Zero or a negative error.
 */
[[nodiscard]] int CloseDescriptor(Process& process, uint64_t fd) noexcept;

/**
 * @brief Duplicates a descriptor into a specified slot, closing the previous destination.
 * @param process Descriptor owner.
 * @param source Descriptor to duplicate.
 * @param target Destination slot number.
 * @return Destination number or a negative error.
 */
[[nodiscard]] int CopyDescriptor(Process& process, uint64_t source, uint64_t target) noexcept;

/**
 * @brief Initializes descriptors in a new process.
 * @param process New process with an empty descriptor table.
 * @param parent Parent to inherit from, or null to install the console.
 * @return False after rolling back a failed inheritance allocation.
 */
[[nodiscard]] bool
InitializeDescriptors(Process& process, const Process* parent, bool isolate = false) noexcept;

/**
 * @brief Drops all process descriptors, optionally restricted to FD_CLOEXEC slots.
 * @param process Descriptor owner.
 * @param onlyExec True to close only descriptors marked for an exec.
 */
void CloseDescriptors(Process& process, bool onlyExec = false) noexcept;

/**
 * @brief Applies close or close-on-exec to an inclusive interval of occupied slots.
 */
int CloseRange(Process& process, unsigned first, unsigned last, unsigned flags) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
