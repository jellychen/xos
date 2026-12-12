/**
 * @file mmu.cc
 * @brief Shared-kernel stage-1 translation and ownership of anonymous user frames.
 */

#include "arch/arm64/mmu.h"

#include "arch/arm64/boot-system.h"
#include "arch/arm64/virt-topology.h"
#include "arch/arm64/physical-pages.h"
#include "arch/arm64/smp.h"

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
// A read-only hardware leaf that logically permits private writes.
constexpr uint64_t kCopyOnWrite = 1ull << 56;
// Software-only attribute retained across fork and protection changes.
constexpr uint64_t kSharedMapping = 1ull << 57;
constexpr uint64_t kNoSharedWrite = 1ull << 58;
constexpr uint64_t kFrameMask     = 0xfffff000;
constexpr uint64_t kKernelRam     = 0x40000000;
constexpr uint64_t kBlockSize    = kUserAperture;
constexpr unsigned kRootShift    = 30;
constexpr unsigned kExtendedRoot = kExtendedMapStart >> kRootShift;
constexpr unsigned kStackRoot    = kNativeStackStart >> kRootShift;
// Both TTBR0_EL1 and TLBI use bits 55:48 when TCR_EL1 selects eight-bit ASIDs.
constexpr unsigned kAsidShift = 48;

// Shared kernel translation tables, installed in every address space.
alignas(kUserPage) constinit uint64_t g_kernelRoot[kPageEntries]{};
alignas(kUserPage) constinit uint64_t g_kernelDevices[kPageEntries]{};
alignas(kUserPage) constinit uint64_t g_kernelRam[kPageEntries]{};
alignas(kUserPage) constinit uint64_t g_kernelImage[kPageEntries]{};
constinit uint16_t g_sharedIdentifier = UINT8_MAX;

/** @brief CPU 0 zero-block size, or zero when DC ZVA is prohibited. */
constinit size_t g_zeroBlock = 0;

/**
 * @brief Clears a full aligned frame through its cacheable kernel alias.
 * @param frame Exclusive physical page, before installing the user mapping.
 */
void ClearFrame(uintptr_t frame) noexcept {
    const size_t block = g_zeroBlock;
    if (block) {
        for (uintptr_t cursor = frame; cursor < frame + kUserPage; cursor += block) {
            asm volatile("dc zva, %0" : : "r"(cursor) : "memory");
        }
    } else {
        __builtin_memset(reinterpret_cast<void*>(frame), 0, kUserPage);
    }
}

/**
 * @brief Invalidates the process's non-global translations on every online core.
 * @param identifier Process ASID, or zero for an inactive staging table.
 */
void InvalidateSpace(uint16_t identifier) noexcept {
    if (identifier != 0) {
        const uint64_t operand = static_cast<uint64_t>(identifier) << kAsidShift;
        asm volatile("dsb ishst; tlbi aside1is, %0; dsb ish; isb" : : "r"(operand) : "memory");
    }
}

/**
 * @brief Removes cached translations for one user leaf on all online CPUs.
 * @param identifier ASID of the address space owning the leaf.
 * @param address Any address within the affected page.
 */
void InvalidateLeaf(uint16_t identifier, uintptr_t address) noexcept {
    const uint64_t operand = (static_cast<uint64_t>(identifier) << kAsidShift) | (address >> 12);
    if (CpuCount() == 1) {
        asm volatile("dsb nshst; tlbi vae1, %0; dsb nsh; isb" : : "r"(operand) : "memory");
    } else {
        asm volatile("dsb ishst; tlbi vae1is, %0; dsb ish; isb" : : "r"(operand) : "memory");
    }
}

/**
 * @brief Keeps unrelated translations resident for a single-page mapping change.
 * @param identifier Process ASID or zero for unpublished staging tables.
 * @param address First page of the modified range.
 * @param pages Modified leaf count. Table removal still uses a full ASID invalidation.
 */
void InvalidateRange(uint16_t identifier, uintptr_t address, size_t pages) noexcept {
    if (pages == 1 && identifier != 0) {
        InvalidateLeaf(identifier, address);
    } else {
        InvalidateSpace(identifier);
    }
}

/**
 * @brief Selects a translation root without displacing translations of other ASIDs.
 * @param root Identity-mapped translation root.
 * @param identifier Tag stored in the ASID field of TTBR0_EL1.
 */
void SelectRoot(const uint64_t* root, uint16_t identifier) noexcept {
    if (identifier == g_sharedIdentifier) {
        // The overflow tag can represent different processes on the same CPU. These TTBRs
        // leave CnP clear, so a local flush removes the previous owner's translations.
        const uint64_t operand = static_cast<uint64_t>(identifier) << kAsidShift;
        asm volatile("dsb nshst; tlbi aside1, %0; dsb nsh; isb" : : "r"(operand) : "memory");
    }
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
 * @brief Resolves the kernel alias of a page-table descriptor.
 * @param entry Present descriptor linking to a child table.
 * @return Identity-mapped pointer to the table.
 */
uint64_t* Table(uint64_t entry) noexcept {
    return reinterpret_cast<uint64_t*>(entry & kFrameMask);
}

/**
 * @brief Claims a cleared page for a hardware translation table.
 * @return Physical address or zero on exhaustion.
 */
uintptr_t ClaimTable() noexcept {
    const uintptr_t page = ClaimPhysicalPage();
    if (page != 0) {
        __builtin_memset(reinterpret_cast<void*>(page), 0, kUserPage);
    }
    return page;
}

/**
 * @brief Checks whether a translation table has any live or reserved entries.
 * @param table Identity-mapped table.
 * @return True if all descriptors are zero.
 */
bool EmptyTable(const uint64_t* table) noexcept {
    for (unsigned index = 0; index < kPageEntries; ++index) {
        if (table[index] != 0) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Releases an unpublished sparse region and all frames owned by it.
 * @param entry Former root descriptor after unlinking and TLB invalidation.
 */
void ReleaseRegion(uint64_t entry) noexcept {
    if (entry == 0) {
        return;
    }
    for (unsigned block = 0; block < kPageEntries; ++block) {
        const uint64_t child = Table(entry)[block];
        if (child == 0) {
            continue;
        }
        for (unsigned index = 0; index < kPageEntries; ++index) {
            const uintptr_t frame = Table(child)[index] & kFrameMask;
            if (frame != 0) {
                ReleasePhysicalPage(frame);
            }
        }
        ReleasePhysicalPage(child & kFrameMask);
    }
    ReleasePhysicalPage(entry & kFrameMask);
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
    uint64_t zva;
    asm volatile("mrs %0, dczid_el0" : "=r"(zva));
    const size_t block = size_t{4} << (zva & 15);
    if (!(zva & 16) && block <= kUserPage) {
        g_zeroBlock = block;
    }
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
    uint64_t features;
    asm volatile("mrs %0, id_aa64mmfr0_el1" : "=r"(features));
    g_sharedIdentifier = ((features >> 4) & 15) == 2 ? UINT16_MAX : UINT8_MAX;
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
    // TCR.A1 selects the TTBR0 tag, with 16-bit ASIDs when the CPU implements them.
    constexpr uint64_t layout =
        25 | (1u << 8) | (1u << 10) | (3u << 12) | (25u << 16) | (1u << 23) | (2ull << 30);
    const uint64_t wideAsid = g_sharedIdentifier == UINT16_MAX ? 1ull << 36 : 0;
    const uint64_t tcr      = layout | (range << 32) | wideAsid;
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
 * @brief Assigns a dedicated tag to low slots and the overflow tag to higher slots.
 * @param slot Zero-based allocated process slot.
 */
void AddressSpace::BindIdentifier(unsigned slot) noexcept {
    identifier_ =
        slot + 1 < g_sharedIdentifier ? static_cast<uint16_t>(slot + 1) : g_sharedIdentifier;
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
 * @brief Finds the exclusive end of the valid region containing the address.
 * @param address User address.
 * @return Exclusive region limit or zero.
 */
uintptr_t AddressSpace::RegionEnd(uintptr_t address) const noexcept {
    if (address >= base_ && address < UserEnd()) {
        return UserEnd();
    }
    if (address >= kExtendedMapStart && address < kExtendedMapEnd) {
        return kExtendedMapEnd;
    }
    if (address >= kNativeStackStart && address < kNativeStackEnd) {
        return kNativeStackEnd;
    }
    return 0;
}

/**
 * @brief Checks an interval against either allocatable mapping region.
 * @param address First byte of the interval.
 * @param length Interval size in bytes.
 * @return True if both bounds are in the same mmap region.
 */
bool AddressSpace::ContainsMapping(uintptr_t address, size_t length) const noexcept {
    return (address >= MapStart() && address < MapEnd() && length <= MapEnd() - address) ||
           (address >= kExtendedMapStart && address < kExtendedMapEnd &&
            length <= kExtendedMapEnd - address);
}

/**
 * @brief Checks a user stack pointer, including the one-past-end initial SP.
 * @param address Stack address.
 * @return True when adjoining an allowed user range.
 */
bool AddressSpace::IsUserStackPointer(uintptr_t address) const noexcept {
    return address != 0 && (RegionEnd(address) != 0 || RegionEnd(address - 1) != 0);
}

/**
 * @brief Resolves a hardware leaf without modifying any page tables.
 * @param address User address.
 * @return Leaf slot or null in a sparse hole.
 */
const uint64_t* AddressSpace::Leaf(uintptr_t address) const noexcept {
    if (address >= base_ && address < UserEnd()) {
        return &leaves_[(address - base_) / kUserPage];
    }
    if (address < kExtendedMapStart || address >= kNativeStackEnd) {
        return nullptr;
    }
    const uint64_t middle = root_[address >> kRootShift];
    if (middle == 0) {
        return nullptr;
    }
    const uint64_t block = Table(middle)[address / kBlockSize % kPageEntries];
    return block == 0 ? nullptr : &Table(block)[address / kUserPage % kPageEntries];
}

/**
 * @brief Resolves a writable leaf slot without adding tables.
 * @param address User address.
 * @return Leaf slot or null.
 */
uint64_t* AddressSpace::Leaf(uintptr_t address) noexcept {
    return const_cast<uint64_t*>(static_cast<const AddressSpace*>(this)->Leaf(address));
}

/**
 * @brief Allocates and links a block's missing translation tables.
 * @param address User address inside an allowed mapping region.
 * @return Leaf slot or null on physical memory exhaustion.
 */
uint64_t* AddressSpace::EnsureLeaf(uintptr_t address) noexcept {
    if (uint64_t* slot = Leaf(address); slot != nullptr) {
        return slot;
    }
    uint64_t&       region = root_[address >> kRootShift];
    const uintptr_t fresh  = region == 0 ? ClaimTable() : 0;
    if (region == 0 && fresh == 0) {
        return nullptr;
    }
    uint64_t*       middle = Table(region != 0 ? region : fresh);
    const uintptr_t block  = ClaimTable();
    if (block == 0) {
        if (fresh != 0) {
            ReleasePhysicalPage(fresh);
        }
        return nullptr;
    }
    middle[address / kBlockSize % kPageEntries] = block | kTable;
    if (fresh != 0) {
        region = fresh | kTable;
    }
    return &Table(block)[address / kUserPage % kPageEntries];
}

/**
 * @brief Releases all private user frames and sparse tables.
 */
void AddressSpace::Reset() noexcept {
    const uint64_t mapped = root_[kExtendedRoot];
    const uint64_t stacks = root_[kStackRoot];
    root_[kExtendedRoot]  = 0;
    root_[kStackRoot]     = 0;
    Unmap(base_, kPageEntries);
    ReleaseRegion(mapped);
    ReleaseRegion(stacks);
    mapped_pages_ = 0;
}

/**
 * @brief Installs a shared mapping and preserves any unbacked reservation.
 * @param address Destination virtual page.
 * @param descriptor Parent leaf, write-protected when its frame is shared.
 * @return True when the mapping is shared or the parent leaf was empty.
 */
bool AddressSpace::ShareLeaf(uintptr_t address, uint64_t& descriptor) noexcept {
    if (descriptor == 0) {
        return true;
    }
    uint64_t* target = EnsureLeaf(address);
    if (target == nullptr) {
        return false;
    }
    if ((descriptor & kValid) != 0) {
        RetainPhysicalPage(descriptor & kFrameMask);
        if ((descriptor & (kUserAccess | kReadOnly | kSharedMapping)) == kUserAccess) {
            descriptor |= kReadOnly | kCopyOnWrite;
        }
    }
    ++mapped_pages_;
    *target = descriptor;
    return true;
}

/**
 * @brief Walks the parent's mapped regions to install a child snapshot.
 * @param source Quiesced parent address space.
 * @return True if every child translation table could be allocated.
 */
bool AddressSpace::ShareLeaves(AddressSpace& source) noexcept {
    for (unsigned index = 0; index < kPageEntries; ++index) {
        if (!ShareLeaf(base_ + index * kUserPage, source.leaves_[index])) {
            return false;
        }
    }
    for (unsigned region = kExtendedRoot; region <= kStackRoot; ++region) {
        if (source.root_[region] == 0) {
            continue;
        }
        const uint64_t* middle = Table(source.root_[region]);
        for (unsigned block = 0; block < kPageEntries; ++block) {
            if (middle[block] == 0) {
                continue;
            }
            const uintptr_t first =
                (static_cast<uintptr_t>(region) << kRootShift) + block * kBlockSize;
            for (unsigned page = 0; page < kPageEntries; ++page) {
                if (!ShareLeaf(first + page * kUserPage, Table(middle[block])[page])) {
                    return false;
                }
            }
        }
    }
    return true;
}

/**
 * @brief Shares the parent's leaves and revokes cached write access before publishing the child.
 * @param source Quiesced parent address space.
 * @return True once the child owns a complete snapshot.
 */
bool AddressSpace::ShareFrom(AddressSpace& source) noexcept {
    Initialize(source.base_);
    const bool complete = ShareLeaves(source);
    InvalidateSpace(source.identifier_);
    if (!complete) {
        // Any changed parent leaf still permits writes and can recover exclusivity on demand.
        Reset();
    }
    return complete;
}

bool AddressSpace::MapSharedFrame(uintptr_t address, uintptr_t frame, MemoryAccess access, bool mayWrite) noexcept {
    if (mapped_pages_ >= limit_pages_ || !frame || frame % kUserPage || address % kUserPage || !ContainsMapping(address, kUserPage)) {
        return false;
    }
    auto* leaf = EnsureLeaf(address);
    if (!leaf || *leaf) {
        return false;
    }
    RetainPhysicalPage(frame);
    ++mapped_pages_;
    *leaf = frame | UserFlags(access) | kSharedMapping | (mayWrite ? 0 : kNoSharedWrite);
    asm volatile("dsb ishst; isb" ::: "memory");
    return true;
}

uintptr_t AddressSpace::SharedByte(uintptr_t address) const noexcept {
    const auto* leaf = Leaf(address);
    constexpr uint64_t mask = kSharedMapping | kValid | kUserAccess;
    return leaf && (*leaf & mask) == mask ? (*leaf & kFrameMask) | (address % kUserPage) : 0;
}

/**
 * @brief Resolves a protected write using the existing frame or a fresh private copy.
 * @param address Faulting user virtual address.
 * @return True when the page now permits writes.
 */
bool AddressSpace::ResolveCopyOnWrite(uintptr_t address) noexcept {
    uint64_t* leaf = Leaf(address);
    if (leaf == nullptr || (*leaf & kCopyOnWrite) == 0) {
        return false;
    }
    const uint64_t  current = *leaf;
    const uintptr_t source  = current & kFrameMask;
    if (!IsPhysicalPageShared(source)) {
        *leaf = current & ~(kCopyOnWrite | kReadOnly);
        InvalidateLeaf(identifier_, address);
        return true;
    }

    const uintptr_t target = ClaimPhysicalPage();
    if (target == 0) {
        return false;
    }
    __builtin_memcpy(
        reinterpret_cast<void*>(target), reinterpret_cast<const void*>(source), kUserPage);

    // Break before make when changing the output address of a valid translation.
    *leaf = 0;
    InvalidateLeaf(identifier_, address);
    *leaf = target | (current & ~(kFrameMask | kCopyOnWrite | kReadOnly));
    asm volatile("dsb ishst; isb" ::: "memory");
    ReleasePhysicalPage(source);
    return true;
}

/**
 * @brief Transfers owned frames and sparse tables from an inactive image.
 * @param staged Inactive space whose frame references are transferred.
 */
void AddressSpace::ReplaceWith(AddressSpace& staged) noexcept {
    Reset();
    Initialize(staged.base_);
    mapped_pages_ = staged.mapped_pages_;
    staged.mapped_pages_ = 0;
    for (unsigned index = 0; index < kPageEntries; ++index) {
        leaves_[index]        = staged.leaves_[index];
        staged.leaves_[index] = 0;
    }
    for (unsigned root = kExtendedRoot; root <= kStackRoot; ++root) {
        root_[root]        = staged.root_[root];
        staged.root_[root] = 0;
    }
    InvalidateSpace(staged.identifier_);
}

/**
 * @brief Allocates mappings, rolling back any partial allocation if a frame cannot be claimed.
 * @param address Page-aligned first user address.
 * @param pages Requested page count.
 * @param access Requested permission.
 * @param pastEnd Trailing pages beyond the file end, reserved without physical frames.
 * @param mode Determines write sharing and private backing allocation.
 * @return True if the entire requested interval was allocated or reserved.
 */
bool AddressSpace::Map(
    uintptr_t    address,
    size_t       pages,
    MemoryAccess access,
    size_t       pastEnd,
    Mapping      mode) noexcept {
    const uintptr_t end = RegionEnd(address);
    if (end == 0 || address % kUserPage != 0 || pages == 0 || pages > (end - address) / kUserPage ||
        pastEnd > pages || mapped_pages_ >= limit_pages_ || pages > limit_pages_ - mapped_pages_) {
        return false;
    }
    for (size_t index = 0; index < pages; ++index) {
        if (const uint64_t* slot = Leaf(address + index * kUserPage);
            slot != nullptr && *slot != 0) {
            return false;
        }
    }

    uint64_t flags = UserFlags(access);
    if (mode == Mapping::SHARED) {
        flags |= kSharedMapping;
    } else if (mode == Mapping::DEFERRED && access == MemoryAccess::READ_WRITE) {
        flags |= kCopyOnWrite | kReadOnly;
    }
    // One zero-filled frame backs untouched leaves of this mapping. It has no hidden
    // reference, so a final write can reuse it and the last unmap returns the frame.
    uintptr_t    zero        = 0;
    const size_t backedPages = pages - pastEnd;
    for (size_t index = 0; index < pages; ++index) {
        uint64_t* slot = EnsureLeaf(address + index * kUserPage);
        if (slot == nullptr) {
            Unmap(address, index + 1);
            return false;
        }
        if (index >= backedPages) {
            ++mapped_pages_;
            *slot = kFilePastEnd;
            continue;
        }
        if (zero) {
            RetainPhysicalPage(zero);
            ++mapped_pages_;
            *slot = zero | flags;
            continue;
        }
        const uintptr_t frame = ClaimPhysicalPage();
        if (frame == 0) {
            Unmap(address, index + 1);
            return false;
        }
        ClearFrame(frame);
        if (mode == Mapping::DEFERRED) {
            zero = frame;
        }
        ++mapped_pages_;
        *slot = frame | flags;
    }
    // Only previously invalid leaves are installed here. Unmap already completed
    // any required invalidation before reusing their slots and physical pages.
    asm volatile("dsb ishst; isb" ::: "memory");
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
    const uintptr_t end = RegionEnd(address);
    if (end == 0 || address % kUserPage != 0 || pages > (end - address) / kUserPage) {
        return false;
    }
    for (size_t index = 0; index < pages; ++index) {
        const uint64_t* slot = Leaf(address + index * kUserPage);
        if (slot == nullptr || (*slot & kValid) == 0 ||
            (access == MemoryAccess::READ_WRITE && (*slot & kNoSharedWrite)) ||
            (access == MemoryAccess::EXECUTE && (*slot & kSharedMapping))) {
            return false;
        }
    }
    if (access == MemoryAccess::EXECUTE) {
        // Publish code written through a writable alias before granting instruction fetches.
        uint64_t ctr;
        asm volatile("mrs %0, ctr_el0" : "=r"(ctr));
        const size_t line = size_t{4} << ((ctr >> 16) & 15);
        for (size_t index = 0; index < pages; ++index) {
            const uintptr_t frame = *Leaf(address + index * kUserPage) & kFrameMask;
            for (size_t byte = 0; byte < kUserPage; byte += line) {
                asm volatile("dc cvau, %0" : : "r"(frame + byte) : "memory");
            }
        }
        asm volatile("dsb ish; ic ialluis; dsb ish; isb" ::: "memory");
    }
    const uint64_t flags = UserFlags(access);
    for (size_t index = 0; index < pages; ++index) {
        uint64_t&       leaf   = *Leaf(address + index * kUserPage);
        const uintptr_t frame  = leaf & kFrameMask;
        const uint64_t  shared = leaf & (kSharedMapping | kNoSharedWrite);
        const bool      copy =
            !shared && access == MemoryAccess::READ_WRITE && IsPhysicalPageShared(frame);
        leaf = frame | flags | shared | (copy ? kCopyOnWrite | kReadOnly : 0);
    }
    InvalidateRange(identifier_, address, pages);
    return true;
}

/**
 * @brief Checks the software marker for an inaccessible page at or beyond a file's end.
 * @param address Faulting user virtual address.
 * @return True for a reserved file page without physical backing.
 */
bool AddressSpace::IsPastFileEnd(uintptr_t address) const noexcept {
    const uint64_t* slot = Leaf(address);
    return slot != nullptr && *slot == kFilePastEnd;
}

/**
 * @brief Detaches empty sparse table pages before returning them to the allocator.
 * @param address First unmapped address.
 * @param pages Unmapped length within the same region.
 */
void AddressSpace::PruneTables(uintptr_t address, size_t pages) noexcept {
    if (address < kExtendedMapStart || address >= kNativeStackEnd || pages == 0) {
        return;
    }
    uint64_t& region = root_[address >> kRootShift];
    if (region == 0) {
        return;
    }
    const unsigned first    = address / kBlockSize % kPageEntries;
    const unsigned last     = (address + (pages - 1) * kUserPage) / kBlockSize % kPageEntries;
    uint64_t*      middle   = Table(region);
    bool           detached = false;
    for (unsigned index = first; index <= last; ++index) {
        if (middle[index] != 0 && EmptyTable(Table(middle[index]))) {
            middle[index] &= ~kValid;
            detached = true;
        }
    }
    if (!detached) {
        return;
    }
    InvalidateSpace(identifier_);
    for (unsigned index = first; index <= last; ++index) {
        if (middle[index] != 0 && (middle[index] & kValid) == 0) {
            ReleasePhysicalPage(middle[index] & kFrameMask);
            middle[index] = 0;
        }
    }
    if (EmptyTable(middle)) {
        const uintptr_t frame = region & kFrameMask;
        region                = 0;
        InvalidateSpace(identifier_);
        ReleasePhysicalPage(frame);
    }
}

/**
 * @brief Removes translations before returning their backing pages to the allocator.
 * @param address First page to unmap.
 * @param pages Number of leaves to clear.
 */
void AddressSpace::Unmap(uintptr_t address, size_t pages) noexcept {
    if (pages == 1 && address >= base_ && address - base_ < kUserAperture) {
        uint64_t& slot = leaves_[(address - base_) / kUserPage];
        const uintptr_t frame = slot & kFrameMask;
        mapped_pages_ -= slot != 0;
        slot = 0;
        InvalidateRange(identifier_, address, 1);
        if (frame) {
            ReleasePhysicalPage(frame);
        }
        return;
    }
    for (size_t index = 0; index < pages; ++index) {
        if (uint64_t* slot = Leaf(address + index * kUserPage); slot != nullptr) {
            mapped_pages_ -= *slot != 0;
            *slot &= ~kValid;
        }
    }
    InvalidateRange(identifier_, address, pages);
    for (size_t index = 0; index < pages; ++index) {
        if (uint64_t* slot = Leaf(address + index * kUserPage); slot != nullptr) {
            if (const uintptr_t frame = *slot & kFrameMask; frame != 0) {
                ReleasePhysicalPage(frame);
            }
            *slot = 0;
        }
    }
    PruneTables(address, pages);
}

/**
 * @brief Checks interval bounds and permissions before accessing any of its pages.
 * @param address First byte of the requested user range.
 * @param length Requested length in bytes.
 * @param access Permission required for every page.
 * @param allowCopyOnWrite True if the caller can resolve a protected write on CPU 0.
 * @return True when user access is valid throughout the range.
 */
bool AddressSpace::CheckAccess(
    uintptr_t    address,
    size_t       length,
    MemoryAccess access,
    bool         allowCopyOnWrite) const noexcept {
    if (length == 0) {
        return true;
    }
    const uintptr_t end = RegionEnd(address);
    if (end == 0 || length > end - address) {
        return false;
    }
    const uintptr_t last      = address + length - 1;
    const uint64_t  writeMask = kReadOnly | (allowCopyOnWrite ? kCopyOnWrite : 0);
    for (uintptr_t page = address & ~(kUserPage - 1); page <= last; page += kUserPage) {
        const uint64_t* slot = Leaf(page);
        if (slot == nullptr || (*slot & kValid) == 0 || (*slot & kUserAccess) == 0 ||
            (access == MemoryAccess::READ_WRITE && (*slot & writeMask) == kReadOnly) ||
            (access == MemoryAccess::EXECUTE && (*slot & kUserNeverExecute) != 0)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Checks the logical user permissions of a mapped range.
 * @param address First byte of the range.
 * @param length Range size in bytes.
 * @param access Required permission.
 * @return True when every page permits the requested operation.
 */
bool AddressSpace::Allows(uintptr_t address, size_t length, MemoryAccess access) const noexcept {
    return CheckAccess(address, length, access, true);
}

/**
 * @brief Searches an interval for unused consecutive pages.
 * @param first Inclusive first byte in the region.
 * @param end Exclusive end of the region.
 * @param pages Number of pages requested.
 * @return Starting address or zero.
 */
uintptr_t AddressSpace::FindRun(uintptr_t first, uintptr_t end, size_t pages) const noexcept {
    size_t count = 0;
    for (uintptr_t address = first; address < end; address += kUserPage) {
        const uint64_t* slot = Leaf(address);
        if (slot != nullptr && *slot != 0) {
            count = 0;
        } else if (++count == pages) {
            return address - (count - 1) * kUserPage;
        }
    }
    return 0;
}

/**
 * @brief Prefers the original mmap interval and uses sparse extended space when it fills.
 * @param pages Number of pages requested.
 * @return Starting address or zero.
 */
uintptr_t AddressSpace::FindFree(size_t pages) const noexcept {
    const uintptr_t low = FindRun(MapStart(), MapEnd(), pages);
    return low != 0 ? low : FindRun(kExtendedMapStart, kExtendedMapEnd, pages);
}

/**
 * @brief Reads an entire user range through the kernel's physical alias.
 * @param output Writable kernel buffer.
 * @param address First user byte.
 * @param length Number of bytes.
 * @return True when all pages were accessible.
 */
bool AddressSpace::Read(void* output, uintptr_t address, size_t length) const noexcept {
    if (length && length <= kUserPage - address % kUserPage && RegionEnd(address)) {
        const uint64_t* slot = Leaf(address);
        if (!slot || (*slot & (kValid | kUserAccess)) != (kValid | kUserAccess)) {
            return false;
        }
        __builtin_memcpy(output, PhysicalByte(*slot, address), length);
        return true;
    }
    if (!Allows(address, length, MemoryAccess::READ_ONLY)) {
        return false;
    }
    auto* bytes = static_cast<unsigned char*>(output);
    while (length != 0) {
        const size_t available = kUserPage - address % kUserPage;
        const size_t chunk     = length < available ? length : available;
        const auto*  frame     = PhysicalByte(*Leaf(address), address);
        __builtin_memcpy(bytes, frame, chunk);
        bytes += chunk;
        address += chunk;
        length -= chunk;
    }
    return true;
}

/**
 * @brief Resolves every writable page before an operation publishes its results.
 * @param address First byte of the user output range.
 * @param length Number of bytes to prepare.
 * @return True when the whole range is hardware-writable.
 */
bool AddressSpace::PrepareWrite(uintptr_t address, size_t length) noexcept {
    if (!Allows(address, length, MemoryAccess::READ_WRITE)) {
        return false;
    }
    if (length == 0) {
        return true;
    }
    const uintptr_t last = address + length - 1;
    for (uintptr_t page = address & ~(kUserPage - 1); page <= last; page += kUserPage) {
        if ((*Leaf(page) & kCopyOnWrite) != 0 && !ResolveCopyOnWrite(page)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Copies to checked frames after resolving any copy-on-write leaves.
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
    if (!initializing) {
        if (length && length <= kUserPage - address % kUserPage && RegionEnd(address)) {
            const uint64_t* slot = Leaf(address);
            if (slot && (*slot & (kValid | kUserAccess | kReadOnly)) == (kValid | kUserAccess)) {
                __builtin_memcpy(PhysicalByte(*slot, address), input, length);
                return true;
            }
        }
        if (!PrepareWrite(address, length)) {
            return false;
        }
        WriteMapped(address, input, length);
        return true;
    }
    if (!Allows(address, length, MemoryAccess::READ_ONLY)) {
        return false;
    }
    if (length != 0) {
        const uintptr_t last = address + length - 1;
        for (uintptr_t page = address & ~(kUserPage - 1); page <= last; page += kUserPage) {
            const uint64_t leaf = *Leaf(page);
            if (IsPhysicalPageShared(leaf & kFrameMask)) {
                return false;
            }
        }
    }
    WriteMapped(address, input, length);
    return true;
}

/**
 * @brief Copies to hardware-writable pages without needing to stop other callers.
 * @param address First destination user byte.
 * @param input Borrowed kernel buffer.
 * @param length Number of bytes to copy.
 * @return True after copying, or false without changing user memory.
 */
bool AddressSpace::WriteDirect(uintptr_t address, const void* input, size_t length) const noexcept {
    if (!CanWriteDirect(address, length)) {
        return false;
    }
    WriteMapped(address, input, length);
    return true;
}

/**
 * @brief Copies kernel data through the physical aliases of validated writable pages.
 * @param address First destination user byte.
 * @param input Borrowed kernel buffer.
 * @param length Number of bytes to copy.
 */
void AddressSpace::WriteMapped(uintptr_t address, const void* input, size_t length) const noexcept {
    const auto* bytes = static_cast<const unsigned char*>(input);
    while (length != 0) {
        const size_t available = kUserPage - address % kUserPage;
        const size_t chunk     = length < available ? length : available;
        auto*        frame     = PhysicalByte(*Leaf(address), address);
        __builtin_memcpy(frame, bytes, chunk);
        bytes += chunk;
        address += chunk;
        length -= chunk;
    }
}

/**
 * @brief Installs this process's user entries alongside the shared kernel mappings.
 */
void AddressSpace::Activate() const noexcept {
    // Two runnable threads in the same address space share the installed root.
    uint64_t current;
    asm volatile("mrs %0, ttbr0_el1" : "=r"(current));
    if (current == (reinterpret_cast<uintptr_t>(root_) |
                    (static_cast<uint64_t>(identifier_) << kAsidShift)) &&
        identifier_ != g_sharedIdentifier) {
        return;
    }
    SelectRoot(root_, identifier_);
}

}  // namespace XOS::MiniOS::Detail
