/**
 * @file foreground-memory.cc
 * @brief Sv39 mappings for the native user window with unmapped guards.
 */

#include "arch/foreground.h"
#include "arch/foreground-smp.h"
#include "arch/riscv64/virt.h"

namespace XOS::MiniOS::Detail {

namespace {

constexpr size_t    kEntries  = kForegroundPageBytes / sizeof(uintptr_t);
constexpr uintptr_t kValid    = 1;
constexpr uintptr_t kRead     = 2;
constexpr uintptr_t kWrite    = 4;
constexpr uintptr_t kExecute  = 8;
constexpr uintptr_t kUser     = 16;
constexpr uintptr_t kAccessed = 64;
constexpr uintptr_t kDirty    = 128;
constexpr uintptr_t kSv39     = uintptr_t{8} << 60;
static_assert(kForegroundBase % (kEntries * kForegroundPageBytes) == 0);
static_assert(kForegroundPageCount <= kEntries);

alignas(kForegroundPageBytes) constinit uintptr_t g_sv39_root[kEntries]{};
alignas(kForegroundPageBytes) constinit uintptr_t g_sv39_middle[kEntries]{};
alignas(kForegroundPageBytes) constinit uintptr_t g_sv39_leaves[kEntries]{};

/**
 * @brief Encodes a physical page number at bit ten in an Sv39 table entry.
 * @param address Aligned physical address.
 * @return Entry bits excluding permissions.
 */
constexpr uintptr_t Frame(uintptr_t address) noexcept {
    return (address >> 12) << 10;
}

}  // namespace

bool Virt::ActivateMappings() noexcept {
    const auto mode = kSv39 | (reinterpret_cast<uintptr_t>(g_sv39_root) >> 12);
    uintptr_t  actual;
    asm volatile("csrw satp, %1; sfence.vma; csrr %0, satp" : "=r"(actual) : "r"(mode) : "memory");
    return mode == actual;
}

/**
 * @brief Leaves all kernel addresses outside the user page tables.
 * @return True when translation is active on the boot hart.
 */
bool InitializeForeground() noexcept {
    if (g_sv39_root[kForegroundBase >> 30]) {
        return true;
    }
    g_sv39_middle[(kForegroundBase >> 21) % kEntries] =
        Frame(reinterpret_cast<uintptr_t>(g_sv39_leaves)) | kValid;
    g_sv39_root[kForegroundBase >> 30] = Frame(reinterpret_cast<uintptr_t>(g_sv39_middle)) | kValid;
    if (!Virt::ActivateMappings()) {
        g_sv39_root[kForegroundBase >> 30] = 0;
        return false;
    }
    StartForegroundCpus();
    return true;
}

/**
 * @brief Installs a protected page or removes its translation.
 * @param page Index within the native window.
 * @param backing Physical frame or zero for an unmapped page.
 * @param writable Whether user stores are allowed.
 * @param executable Whether to permit instruction fetches.
 */
void SetForegroundPage(unsigned page, uintptr_t backing, bool writable, bool executable) noexcept {
    const auto address = kForegroundBase + page * kForegroundPageBytes;
    const auto access  = writable ? kWrite | kDirty : (executable ? kExecute : 0);
    g_sv39_leaves[page] =
        backing ? Frame(backing) | kValid | kUser | kAccessed | kRead | access : 0;
    asm volatile("sfence.vma %0, zero" : : "r"(address) : "memory");
    InvalidateForegroundSlices();
}

/**
 * @brief Synchronizes executable writes locally and on the next worker dispatch.
 */
void SynchronizeForegroundCode() noexcept {
    asm volatile("fence rw, rw; fence.i" ::: "memory");
    InvalidateForegroundSlices();
}

}  // namespace XOS::MiniOS::Detail
