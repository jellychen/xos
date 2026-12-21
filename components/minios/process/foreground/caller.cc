/**
 * @file caller.cc
 * @brief Resolves and publishes descriptors in the active foreground table.
 */

#include "process/foreground/caller.h"

#include "process/foreground/resources.h"
#include "abi/syscall.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Tries a descriptor number without narrowing untrusted arguments first.
 * @param process Borrowed caller view.
 * @param fd Descriptor number.
 * @return Occupied slot or null if invalid or closed.
 */
Descriptor* ResolveDescriptor(Process& process, uint64_t fd) noexcept {
    auto& table = process.descriptors_;
    return table.Contains(fd) ? &table[fd] : nullptr;
}

/**
 * @brief Installs a live description at the lowest free slot in the allowed range.
 * @param process Active caller view.
 * @param description Resource to retain on success.
 * @param flags Inheritance flags on the newly published descriptor.
 * @param minimum Lowest allowed number.
 * @return Descriptor number or a negative error with no published reference.
 */
int ClaimDescriptor(
    Process&         process,
    OpenDescription& description,
    unsigned         flags,
    unsigned         minimum) noexcept {
    auto&      table = process.descriptors_;
    const auto fd    = table.Find(minimum, false);
    if (fd >= ForegroundDescriptorLimit()) {
        return -Abi::kFileLimit;
    }
    return table.Install(fd, description, flags) ? static_cast<int>(fd) : -Abi::kNoMemory;
}

}  // namespace XOS::MiniOS::Detail
