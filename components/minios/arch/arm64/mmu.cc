/**
 * @file mmu.cc
 * @brief Shared-kernel stage-1 translation and ownership of anonymous user frames.
 */

#include "arch/arm64/mmu.h"

#include "arch/arm64/boot-system.h"
#include "arch/arm64/virt-topology.h"
#include "kernel/page-slots.h"

extern "C" {
extern char __image_start[];
extern char __rodata_start[];
extern char __data_start[];
}

namespace XOS::MiniOS::Detail {
namespace {

// AArch64 stage-1 descriptor bits for a 4 KiB granule.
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
// Hardware treats this descriptor as invalid. The software bit reserves a SIGBUS page.
constexpr uint64_t kFilePastEnd = 1ull << 55;
constexpr uint64_t kFrameMask   = 0xfffff000;
constexpr uint64_t kKernelRam   = 0x40000000;
constexpr uint64_t kBlockSize   = kUserAperture;
constexpr unsigned kFrameCount  = 128;
// Both TTBR0_EL1 and TLBI use bits 55:48 when TCR_EL1 selects eight-bit ASIDs.
constexpr unsigned kAsidShift = 48;

// Shared kernel tables and a fixed pool of pages independently owned by each address space.
alignas(kUserPage) constinit uint64_t g_kernelRoot[kPageEntries]{};
alignas(kUserPage) constinit uint64_t g_kernelDevices[kPageEntries]{};
alignas(kUserPage) constinit uint64_t g_kernelRam[kPageEntries]{};
alignas(kUserPage) constinit uint64_t g_kernelImage[kPageEntries]{};
alignas(kUserPage) constinit unsigned char g_frames[kFrameCount][kUserPage]{};
constinit PageSlots<kFrameCount> g_freeFrames;

/**
 * @brief Invalidates the process's non-global translations on every online core.
 * @param identifier Eight-bit ASID, or zero when the table has never been active.
 */
void InvalidateSpace(uint8_t identifier) noexcept {
    if (identifier != 0) {
        const uint64_t operand = static_cast<uint64_t>(identifier) << kAsidShift;
        asm volatile("dsb ishst; tlbi aside1is, %0; dsb ish; isb" : : "r"(operand) : "memory");
    }
}

/**
 * @brief Selects a translation root without displacing translations of other ASIDs.
 * @param root Identity-mapped translation root.
 * @param identifier Eight-bit ASID stored in TTBR0_EL1 bits 55 through 48.
 */
void SelectRoot(const uint64_t* root, uint8_t identifier) noexcept {
    const uint64_t value =
        reinterpret_cast<uintptr_t>(root) | (static_cast<uint64_t>(identifier) << kAsidShift);
    asm volatile("dsb ishst; msr ttbr0_el1, %0; isb" : : "r"(value) : "memory");
}

/**
 * @brief Produces stage-1 leaf flags for a user mapping under the W^X policy.
 * @param access Requested user permissions.
 * @return Descriptor attributes excluding the physical frame.
 */
uint64_t UserFlags(MemoryAccess access) noexcept {
    uint64_t flags = kTable | kInnerShareable | kAccessed | kNotGlobal | kPrivilegedNeverExecute;
    if (access != MemoryAccess::READ_WRITE) {
        flags |= kReadOnly;
    }
    if (access != MemoryAccess::EXECUTE) {
        flags |= kUserNeverExecute;
    }
    if (access != MemoryAccess::NONE) {
        flags |= kUserAccess;
    }
    return flags;
}

/**
 * @brief Claims an uninitialized frame for a caller that will fill it before publishing a leaf.
 * @return Kernel alias of the physical frame, or zero on pool exhaustion.
 */
uintptr_t ClaimFrame() noexcept {
    const size_t index = g_freeFrames.Claim();
    return index == kFrameCount ? 0 : reinterpret_cast<uintptr_t>(g_frames[index]);
}

/**
 * @brief Releases a frame from one installed user leaf.
 * @param descriptor Live user page descriptor.
 */
void FreeFrame(uint64_t descriptor) noexcept {
    const uintptr_t first = reinterpret_cast<uintptr_t>(g_frames);
    g_freeFrames.Release(((descriptor & kFrameMask) - first) / kUserPage);
}

/**
 * @brief Identity maps high GIC redistributors in the privileged first-level table.
 * @param base Physical start of the MMIO region.
 * @param size Byte count of the region.
 */
void MapRedistributors(uintptr_t base, size_t size) noexcept {
    // The low redistributor already uses the device map below RAM. QEMU places an
    // additional region at 256 GiB when its low register space is exhausted.
    constexpr uintptr_t block = 1ull << 30;
    constexpr uintptr_t limit = 1ull << 39;
    if (base < 2 * block || base >= limit || size > limit - base) {
        return;
    }
    for (uintptr_t address = base & ~(block - 1); address < base + size; address += block) {
        g_kernelRoot[address / block] = address | kValid | kAttrDevice | kAccessed |
                                        kPrivilegedNeverExecute | kUserNeverExecute;
    }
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
    g_kernelRoot[0] = reinterpret_cast<uintptr_t>(g_kernelDevices) | kTable;
    g_kernelRoot[1] = reinterpret_cast<uintptr_t>(g_kernelRam) | kTable;
    for (unsigned index = 0; index < kPageEntries; ++index) {
        const uintptr_t device = index * kBlockSize;
        // A low Linux aperture can replace these blocks. A global device translation would
        // continue to match there even after entering a process with a different ASID.
        const uint64_t deviceScope =
            device >= kCompatLowFirst && device < kCompatLowEnd ? kNotGlobal : 0;
        g_kernelDevices[index] = device | kValid | kAttrDevice | kAccessed | noExec | deviceScope;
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

    // The separate image stays privileged, read-only and non-executable after boot.
    static_assert(kBootSystemBase % kBlockSize == 0);
    static_assert(kBootSystemCapacity % kBlockSize == 0);
    for (uintptr_t address = kBootSystemBase; address < kBootSystemBase + kBootSystemCapacity;
         address += kBlockSize) {
        g_kernelRam[(address - kKernelRam) / kBlockSize] |= kReadOnly;
    }

    if (HasVirtGicV3()) {
        VisitVirtRedistributors(MapRedistributors);
    }
    InitializeCpuMemory();
}

/**
 * @brief Programs this CPU's EL1 translation control using the shared root.
 */
void InitializeCpuMemory() noexcept {
    // Keep 39-bit TTBR0 addresses and allow the CPU to address high QEMU MMIO.
    uint64_t features;
    asm volatile("mrs %0, id_aa64mmfr0_el1" : "=r"(features));
    const uint64_t range = (features & 15) > 5 ? 5 : features & 15;
    // TCR.AS and TCR.A1 are zero: portable eight-bit ASIDs are selected by TTBR0.
    constexpr uint64_t layout =
        25 | (1u << 8) | (1u << 10) | (3u << 12) | (25u << 16) | (1u << 23) | (2ull << 30);
    const uint64_t tcr = layout | (range << 32);
    asm volatile("msr mair_el1, %0; msr tcr_el1, %1; isb" : : "r"(0xffull), "r"(tcr) : "memory");
    ActivateKernelMemory();
    asm volatile("tlbi vmalle1; dsb nsh; isb" ::: "memory");

    uint64_t control;
    asm volatile("mrs %0, sctlr_el1" : "=r"(control));
    control |= 1;
    asm volatile("msr sctlr_el1, %0; isb" : : "r"(control) : "memory");
}

/**
 * @brief Returns to privileged-only mappings.
 */
void ActivateKernelMemory() noexcept {
    SelectRoot(g_kernelRoot, 0);
}

/**
 * @brief Assigns the permanent identifier associated with one concurrent process slot.
 * @param identifier Unique nonzero ASID.
 */
void AddressSpace::BindIdentifier(uint8_t identifier) noexcept {
    identifier_ = identifier;
}

/**
 * @brief Links the shared kernel mapping alongside the selected private user table.
 * @param base Starting user address of the selected ABI.
 */
void AddressSpace::Initialize(uintptr_t base) noexcept {
    base_ = base;
    for (unsigned index = 0; index < kPageEntries; ++index) {
        root_[index] = g_kernelRoot[index];
    }

    // Low ELF images share a first-level entry with devices. Copy the privileged block
    // descriptors and replace only the selected 2 MiB image range.
    const size_t rootIndex = base >> 30;
    for (unsigned index = 0; index < kPageEntries; ++index) {
        middle_[index] = rootIndex == 0 ? g_kernelDevices[index] : 0;
    }
    middle_[(base / kBlockSize) % kPageEntries] = reinterpret_cast<uintptr_t>(leaves_) | kTable;
    root_[rootIndex]                            = reinterpret_cast<uintptr_t>(middle_) | kTable;
}

/**
 * @brief Releases all frames owned by this address space.
 */
void AddressSpace::Reset() noexcept {
    Unmap(base_, kPageEntries);
}

/**
 * @brief Builds a private snapshot for a child while retaining the source's live mappings.
 * @param source Parent address space.
 * @return True if every backed frame was copied.
 */
bool AddressSpace::CopyFrom(const AddressSpace& source) noexcept {
    Initialize(source.base_);
    for (unsigned index = 0; index < kPageEntries; ++index) {
        const uint64_t leaf = source.leaves_[index];
        if ((leaf & kValid) == 0) {
            leaves_[index] = leaf;
            continue;
        }

        const uintptr_t frame = ClaimFrame();
        if (frame == 0) {
            Reset();
            return false;
        }
        const auto* input  = reinterpret_cast<const unsigned char*>(leaf & kFrameMask);
        auto*       output = reinterpret_cast<unsigned char*>(frame);
        __builtin_memcpy(output, input, kUserPage);
        leaves_[index] = frame | (leaf & ~kFrameMask);
    }
    return true;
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
    InvalidateSpace(staged.identifier_);
    Initialize(staged.base_);
}

/**
 * @brief Allocates mappings, rolling back any partial allocation if a frame cannot be claimed.
 * @param address Page-aligned first user address.
 * @param pages Requested page count.
 * @param access Requested permission.
 * @param pastEnd Trailing pages beyond the file end, reserved without physical frames.
 * @return True if the entire requested interval was allocated or reserved.
 */
bool AddressSpace::Map(
    uintptr_t    address,
    size_t       pages,
    MemoryAccess access,
    size_t       pastEnd) noexcept {
    if (address < base_ || address >= UserEnd() || address % kUserPage != 0 || pages == 0 ||
        pages > (UserEnd() - address) / kUserPage || pastEnd > pages) {
        return false;
    }
    const size_t first = (address - base_) / kUserPage;
    for (size_t index = 0; index < pages; ++index) {
        if (leaves_[first + index] != 0) {
            return false;
        }
    }

    const uint64_t flags       = UserFlags(access);
    const size_t   backedPages = pages - pastEnd;
    for (size_t index = 0; index < backedPages; ++index) {
        const uintptr_t frame = ClaimFrame();
        if (frame == 0) {
            Unmap(address, index);
            return false;
        }
        __builtin_memset(reinterpret_cast<void*>(frame), 0, kUserPage);
        leaves_[first + index] = frame | flags;
    }
    for (size_t index = backedPages; index < pages; ++index) {
        leaves_[first + index] = kFilePastEnd;
    }
    InvalidateSpace(identifier_);
    return true;
}

/**
 * @brief Validates every page before changing a range's access permissions.
 * @param address User virtual start of the range.
 * @param pages Number of valid, backed leaves.
 * @param access New permission.
 * @return True when the full range could be updated.
 */
bool AddressSpace::Protect(uintptr_t address, size_t pages, MemoryAccess access) noexcept {
    if (address < base_ || address >= UserEnd() || address % kUserPage != 0 ||
        pages > (UserEnd() - address) / kUserPage) {
        return false;
    }
    const size_t first = (address - base_) / kUserPage;
    for (size_t index = 0; index < pages; ++index) {
        if ((leaves_[first + index] & kValid) == 0) {
            return false;
        }
    }
    const uint64_t flags = UserFlags(access);
    for (size_t index = 0; index < pages; ++index) {
        uint64_t& leaf = leaves_[first + index];
        leaf           = (leaf & kFrameMask) | flags;
    }
    InvalidateSpace(identifier_);
    return true;
}

/**
 * @brief Checks the software marker for an inaccessible page at or beyond a file's end.
 * @param address Faulting user virtual address.
 * @return True for a reserved file page without physical backing.
 */
bool AddressSpace::IsPastFileEnd(uintptr_t address) const noexcept {
    return address >= MapStart() && address < MapEnd() &&
           leaves_[(address - base_) / kUserPage] == kFilePastEnd;
}

/**
 * @brief Removes mappings and releases their frames.
 * @param address First user page in a validated interval.
 * @param pages Number of leaves to clear.
 */
void AddressSpace::Unmap(uintptr_t address, size_t pages) noexcept {
    const size_t first = (address - base_) / kUserPage;
    for (size_t index = 0; index < pages; ++index) {
        uint64_t& leaf = leaves_[first + index];
        if ((leaf & kValid) != 0) {
            FreeFrame(leaf);
        }
        leaf = 0;
    }
    InvalidateSpace(identifier_);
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
    if (address < base_ || address >= UserEnd() || length > UserEnd() - address) {
        return false;
    }
    const size_t first = (address - base_) / kUserPage;
    const size_t last  = (address - base_ + length - 1) / kUserPage;
    for (size_t index = first; index <= last; ++index) {
        const uint64_t leaf = leaves_[index];
        if ((leaf & kValid) == 0 || (leaf & kUserAccess) == 0 ||
            (access == MemoryAccess::READ_WRITE && (leaf & kReadOnly)) ||
            (access == MemoryAccess::EXECUTE && (leaf & kUserNeverExecute))) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Scans the private mmap subrange for enough consecutive free pages.
 * @param pages Number of pages requested.
 * @return Available starting address or zero if fragmented or exhausted.
 */
uintptr_t AddressSpace::FindFree(size_t pages) const noexcept {
    size_t count = 0;
    for (uintptr_t address = MapStart(); address < MapEnd(); address += kUserPage) {
        if (leaves_[(address - base_) / kUserPage] != 0) {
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
    while (length != 0) {
        const size_t available = kUserPage - address % kUserPage;
        const size_t chunk     = length < available ? length : available;
        const auto*  frame     = PhysicalByte(leaves_[(address - base_) / kUserPage], address);
        __builtin_memcpy(bytes, frame, chunk);
        bytes += chunk;
        address += chunk;
        length -= chunk;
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
    while (length != 0) {
        const size_t available = kUserPage - address % kUserPage;
        const size_t chunk     = length < available ? length : available;
        auto*        frame     = PhysicalByte(leaves_[(address - base_) / kUserPage], address);
        __builtin_memcpy(frame, bytes, chunk);
        bytes += chunk;
        address += chunk;
        length -= chunk;
    }
    return true;
}

/**
 * @brief Installs this process's user entries alongside the shared kernel mappings.
 */
void AddressSpace::Activate() const noexcept {
    SelectRoot(root_, identifier_);
}

}  // namespace XOS::MiniOS::Detail
