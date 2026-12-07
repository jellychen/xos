/**
 * @file mmu.cc
 * @brief Single-CPU stage-1 translation and ownership of anonymous user frames.
 */

#include "arch/arm64/mmu.h"

extern "C" {
extern char __image_start[];
extern char __rodata_start[];
extern char __data_start[];
}

namespace XOS::MiniOS::Detail {
namespace {

// AArch64 stage-1 descriptor bits for a 4 KiB granule and a 32-bit physical address space.
constexpr uint64_t kValid                  = 1;
constexpr uint64_t kTable                  = 3;
constexpr uint64_t kAttrDevice             = 1 << 2;
constexpr uint64_t kUserAccess             = 1 << 6;
constexpr uint64_t kReadOnly               = 1 << 7;
constexpr uint64_t kInnerShareable         = 3 << 8;
constexpr uint64_t kAccessed               = 1 << 10;
constexpr uint64_t kNotGlobal              = 1 << 11;
constexpr uint64_t kPrivilegedNeverExecute = 1ull << 53;
constexpr uint64_t kUserNeverExecute       = 1ull << 54;
constexpr uint64_t kFrameMask              = 0xfffff000;
constexpr uint64_t kKernelRam              = 0x40000000;
constexpr uint64_t kBlockSize              = 2 * 1024 * 1024;
constexpr unsigned kFrameCount             = 128;

// Shared kernel tables and a fixed pool of pages independently owned by each address space.
alignas(kUserPage) constinit uint64_t g_kernelRoot[kPageEntries]{};
alignas(kUserPage) constinit uint64_t g_kernelRam[kPageEntries]{};
alignas(kUserPage) constinit uint64_t g_kernelImage[kPageEntries]{};
alignas(kUserPage) constinit unsigned char g_frames[kFrameCount][kUserPage]{};
constinit bool g_owned[kFrameCount]{};

/**
 * @brief Flushes all EL1 translations after publishing table changes.
 */
void Flush() noexcept {
    asm volatile("dsb ishst; tlbi vmalle1is; dsb ish; isb" ::: "memory");
}

/**
 * @brief Installs a translation root before invalidating stale address-space entries.
 * @param root Identity-mapped translation root.
 */
void SelectRoot(const uint64_t* root) noexcept {
    asm volatile("dsb ishst; msr ttbr0_el1, %0; isb" : : "r"(root) : "memory");
    Flush();
}

/**
 * @brief Allocates and clears a frame before exposing it to the next process.
 * @return Kernel alias of the physical frame, or zero on pool exhaustion.
 */
uintptr_t ClaimFrame() noexcept {
    for (unsigned index = 0; index < kFrameCount; ++index) {
        if (!g_owned[index]) {
            g_owned[index] = true;
            for (unsigned char& byte : g_frames[index]) {
                byte = 0;
            }
            return reinterpret_cast<uintptr_t>(g_frames[index]);
        }
    }
    return 0;
}

/**
 * @brief Releases a frame from one installed user leaf.
 * @param descriptor Live user page descriptor.
 */
void FreeFrame(uint64_t descriptor) noexcept {
    const uintptr_t first = reinterpret_cast<uintptr_t>(g_frames);
    g_owned[((descriptor & kFrameMask) - first) / kUserPage] = false;
}

/**
 * @brief Translates a checked user address using the software view of the page table.
 * @param descriptor Valid leaf describing the addressed user byte.
 * @param address User address within that leaf.
 * @return Kernel alias of the physical byte.
 */
unsigned char* PhysicalByte(uint64_t descriptor, uintptr_t address) noexcept {
    return reinterpret_cast<unsigned char*>((descriptor & kFrameMask) | (address % kUserPage));
}

}  // namespace

/**
 * @brief Creates device, kernel image and RAM mappings before enabling the MMU.
 */
void InitializeMemory() noexcept {
    const auto     image  = reinterpret_cast<uintptr_t>(__image_start);
    const auto     rodata = reinterpret_cast<uintptr_t>(__rodata_start);
    const auto     data   = reinterpret_cast<uintptr_t>(__data_start);
    const uint64_t noExec = kPrivilegedNeverExecute | kUserNeverExecute;

    // Low MMIO stays privileged and non-executable. Kernel RAM uses cached normal memory
    // attributes.
    g_kernelRoot[0] = kValid | kAttrDevice | kAccessed | noExec;
    g_kernelRoot[1] = reinterpret_cast<uintptr_t>(g_kernelRam) | kTable;
    for (unsigned index = 0; index < kPageEntries; ++index) {
        g_kernelRam[index] =
            (kKernelRam + index * kBlockSize) | kValid | kInnerShareable | kAccessed | noExec;

        const uintptr_t address = image + index * kUserPage;
        uint64_t        flags   = kTable | kInnerShareable | kAccessed | kUserNeverExecute;
        if (address < data) {
            flags |= kReadOnly;
        }
        if (address >= rodata) {
            flags |= kPrivilegedNeverExecute;
        }
        g_kernelImage[index] = address | flags;
    }
    g_kernelRam[(image - kKernelRam) / kBlockSize] =
        reinterpret_cast<uintptr_t>(g_kernelImage) | kTable;

    // 39-bit TTBR0 addresses, 4 KiB granule, 32-bit PA, TTBR1 disabled.
    constexpr uint64_t tcr =
        25 | (1u << 8) | (1u << 10) | (3u << 12) | (25u << 16) | (1u << 23) | (2ull << 30);
    asm volatile("msr mair_el1, %0; msr tcr_el1, %1; isb" : : "r"(0xffull), "r"(tcr) : "memory");
    ActivateKernelMemory();

    uint64_t control;
    asm volatile("mrs %0, sctlr_el1" : "=r"(control));
    control |= 1;
    asm volatile("msr sctlr_el1, %0; isb" : : "r"(control) : "memory");
}

/**
 * @brief Returns to privileged-only mappings.
 */
void ActivateKernelMemory() noexcept {
    SelectRoot(g_kernelRoot);
}

/**
 * @brief Links this address space to the shared kernel mapping and its private user table.
 */
void AddressSpace::Initialize() noexcept {
    root_[0]               = g_kernelRoot[0];
    root_[1]               = g_kernelRoot[1];
    root_[kUserBase >> 30] = reinterpret_cast<uintptr_t>(middle_) | kTable;
    middle_[0]             = reinterpret_cast<uintptr_t>(leaves_) | kTable;
}

/**
 * @brief Releases all frames owned by this address space.
 */
void AddressSpace::Reset() noexcept {
    Unmap(kUserBase, kPageEntries);
}

/**
 * @brief Transfers owned leaf frames after tearing down the previous, inactive mappings.
 * @param staged Inactive space whose frame references are transferred.
 */
void AddressSpace::ReplaceWith(AddressSpace& staged) noexcept {
    Reset();
    for (unsigned index = 0; index < kPageEntries; ++index) {
        leaves_[index]        = staged.leaves_[index];
        staged.leaves_[index] = 0;
    }
    Initialize();
}

/**
 * @brief Allocates mappings, rolling back any partial allocation if a frame cannot be claimed.
 * @param address Page-aligned first user address.
 * @param pages Requested page count.
 * @param access Requested permission.
 * @return True if the entire requested interval was allocated.
 */
bool AddressSpace::Map(uintptr_t address, size_t pages, MemoryAccess access) noexcept {
    if (address < kUserBase || address >= kUserEnd || address % kUserPage != 0 || pages == 0 ||
        pages > (kUserEnd - address) / kUserPage) {
        return false;
    }
    const size_t first = (address - kUserBase) / kUserPage;
    for (size_t index = 0; index < pages; ++index) {
        if (leaves_[first + index] != 0) {
            return false;
        }
    }

    uint64_t flags =
        kTable | kInnerShareable | kAccessed | kUserAccess | kNotGlobal | kPrivilegedNeverExecute;
    if (access != MemoryAccess::READ_WRITE) {
        flags |= kReadOnly;
    }
    if (access != MemoryAccess::EXECUTE) {
        flags |= kUserNeverExecute;
    }
    for (size_t index = 0; index < pages; ++index) {
        const uintptr_t frame = ClaimFrame();
        if (frame == 0) {
            Unmap(address, index);
            return false;
        }
        leaves_[first + index] = frame | flags;
    }
    Flush();
    return true;
}

/**
 * @brief Removes mappings and releases their frames.
 * @param address First user page in a validated interval.
 * @param pages Number of leaves to clear.
 */
void AddressSpace::Unmap(uintptr_t address, size_t pages) noexcept {
    const size_t first = (address - kUserBase) / kUserPage;
    for (size_t index = 0; index < pages; ++index) {
        uint64_t& leaf = leaves_[first + index];
        if (leaf != 0) {
            FreeFrame(leaf);
            leaf = 0;
        }
    }
    Flush();
}

/**
 * @brief Checks interval bounds before testing each mapped user page.
 * @param address First byte of the requested user range.
 * @param length Requested length in bytes.
 * @param access Permission required for every page.
 * @return True when user access is valid throughout the range.
 */
bool AddressSpace::Allows(uintptr_t address, size_t length, MemoryAccess access) const noexcept {
    if (length == 0) {
        return true;
    }
    if (address < kUserBase || address >= kUserEnd || length > kUserEnd - address) {
        return false;
    }
    const size_t first = (address - kUserBase) / kUserPage;
    const size_t last  = (address - kUserBase + length - 1) / kUserPage;
    for (size_t index = first; index <= last; ++index) {
        const uint64_t leaf = leaves_[index];
        if (leaf == 0 || (access == MemoryAccess::READ_WRITE && (leaf & kReadOnly)) ||
            (access == MemoryAccess::EXECUTE && (leaf & kUserNeverExecute))) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Scans the mmap subrange for enough consecutive free pages.
 * @param pages Number of pages requested.
 * @return Available starting address or zero if fragmented or exhausted.
 */
uintptr_t AddressSpace::FindFree(size_t pages) const noexcept {
    size_t count = 0;
    for (uintptr_t address = kMapStart; address < kMapEnd; address += kUserPage) {
        if (leaves_[(address - kUserBase) / kUserPage] != 0) {
            count = 0;
        } else if (++count == pages) {
            return address - (count - 1) * kUserPage;
        }
    }
    return 0;
}

/**
 * @brief Reads an entire user range through the kernel's physical alias.
 * @param output Writable kernel buffer.
 * @param address First user byte.
 * @param length Number of bytes.
 * @return True when all pages were accessible.
 */
bool AddressSpace::Read(void* output, uintptr_t address, size_t length) const noexcept {
    if (!Allows(address, length, MemoryAccess::READ_ONLY)) {
        return false;
    }
    auto* bytes = static_cast<unsigned char*>(output);
    for (size_t index = 0; index < length; ++index, ++address) {
        bytes[index] = *PhysicalByte(leaves_[(address - kUserBase) / kUserPage], address);
    }
    return true;
}

/**
 * @brief Copies to mapped frames, requiring writable user leaves outside image loading.
 * @param address First destination user byte.
 * @param input Source kernel bytes.
 * @param length Number of bytes to copy.
 * @param initializing True when loading an image before its first execution.
 * @return True when all pages passed access checks.
 */
bool AddressSpace::Write(
    uintptr_t   address,
    const void* input,
    size_t      length,
    bool        initializing) noexcept {
    if (!Allows(
            address, length, initializing ? MemoryAccess::READ_ONLY : MemoryAccess::READ_WRITE)) {
        return false;
    }
    const auto* bytes = static_cast<const unsigned char*>(input);
    for (size_t index = 0; index < length; ++index, ++address) {
        *PhysicalByte(leaves_[(address - kUserBase) / kUserPage], address) = bytes[index];
    }
    return true;
}

/**
 * @brief Installs this process's user entries alongside the shared kernel mappings.
 */
void AddressSpace::Activate() const noexcept {
    SelectRoot(root_);
}

}  // namespace XOS::MiniOS::Detail
