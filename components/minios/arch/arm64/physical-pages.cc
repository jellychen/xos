/**
 * @file physical-pages.cc
 * @brief Boot reservations and on-demand page allocation on Arm virt.
 */

#include "arch/arm64/physical-pages.h"

#include "arch/arm64/mmu.h"
#include "arch/arm64/smp.h"
#include "arch/arm64/virt-topology.h"

namespace XOS::MiniOS::Detail {
namespace {

// The fixed reserve also supports the original 8 MiB configuration with a framebuffer.
constexpr size_t kReservePages = 128;
alignas(kUserPage) constinit unsigned char g_reserve[kReservePages][kUserPage]{};
constinit size_t   g_reserveUsed = 0;
constinit uint32_t g_reserveReferences[kReservePages]{};

// CPU 0 owns the allocator. Returned pages carry the free-list link until reclaimed.
constinit uintptr_t g_free          = 0;
constinit uintptr_t g_next          = 0;
constinit uintptr_t g_end           = 0;
constinit uintptr_t g_ramBase       = 0;
constinit uint32_t* g_ramReferences = nullptr;

/**
 * @brief Finds the CPU 0 reference counter for an allocated page.
 * @param page Physical page in the built-in reserve or discovered RAM interval.
 * @return Counter stored independently of the page contents.
 */
uint32_t& References(uintptr_t page) noexcept {
    const auto reserve = reinterpret_cast<uintptr_t>(g_reserve);
    if (page >= reserve && page - reserve < sizeof(g_reserve)) {
        return g_reserveReferences[(page - reserve) / kUserPage];
    }
    return g_ramReferences[(page - g_ramBase) / kUserPage];
}

}  // namespace

/**
 * @brief Finds the page-aligned interval outside the kernel, devices, CPU stacks and firmware data.
 */
void InitializePhysicalPages() noexcept {
    g_next = (CpuStorageEnd() + kUserPage - 1) & ~(kUserPage - 1);
    g_end  = VirtAllocationEnd(g_next) & ~(kUserPage - 1);

    // Reserve a dense counter array before handing out scheduler memory or frames.
    const size_t ramPages = AvailableBootRam() / kUserPage;
    g_ramBase             = g_next;
    g_ramReferences       = static_cast<uint32_t*>(ReserveBootRam(ramPages * sizeof(uint32_t)));
}

/**
 * @brief Reports contiguous memory that has yet to be claimed.
 * @return Bytes available after the fixed reservations.
 */
size_t AvailableBootRam() noexcept {
    return g_end > g_next ? g_end - g_next : 0;
}

/**
 * @brief Takes a contiguous prefix of the unallocated physical interval.
 * @param bytes Positive size in bytes rounded up to a page boundary.
 * @return Address of the region or null if it does not fit.
 */
void* ReserveBootRam(size_t bytes) noexcept {
    if (bytes == 0 || bytes > AvailableBootRam()) {
        return nullptr;
    }
    const uintptr_t first = g_next;
    g_next += (bytes + kUserPage - 1) & ~(kUserPage - 1);
    return reinterpret_cast<void*>(first);
}

/**
 * @brief Reuses an old frame before claiming previously unused RAM.
 * @return Frame address or zero if no memory remains.
 */
uintptr_t ClaimPhysicalPage() noexcept {
    uintptr_t page = g_free;
    if (page != 0) {
        g_free = *reinterpret_cast<uintptr_t*>(page);
    } else if (g_reserveUsed < kReservePages) {
        page = reinterpret_cast<uintptr_t>(g_reserve[g_reserveUsed++]);
    } else {
        page = reinterpret_cast<uintptr_t>(ReserveBootRam(kUserPage));
    }
    if (page != 0) {
        References(page) = 1;
    }
    return page;
}

/**
 * @brief Retains a frame while installing another mapping to it.
 * @param page Allocated physical frame address.
 */
void RetainPhysicalPage(uintptr_t page) noexcept {
    ++References(page);
}

/**
 * @brief Tests whether a frame must be copied before writing to it privately.
 * @param page Allocated physical frame address.
 * @return True when another owner still refers to the frame.
 */
bool IsPhysicalPageShared(uintptr_t page) noexcept {
    return References(page) > 1;
}

/**
 * @brief Removes a reference and returns an unowned frame to the free list.
 * @param page Address of a frame no longer needed by the releasing owner.
 */
void ReleasePhysicalPage(uintptr_t page) noexcept {
    const unsigned remaining = --References(page);
    if (remaining == 1 && g_exclusiveFrameHook) {
        g_exclusiveFrameHook(page);
    } else if (!remaining) {
        *reinterpret_cast<uintptr_t*>(page) = g_free;
        g_free                              = page;
    }
}

}  // namespace XOS::MiniOS::Detail
