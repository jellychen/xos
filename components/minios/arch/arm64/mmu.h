/**
 * @file mmu.h
 * @brief AArch64 page tables and checked access to process memory.
 */

#ifndef MINIOS_ARCH_ARM64_MMU_H
#define MINIOS_ARCH_ARM64_MMU_H

#include "arch/arm64/image-range.h"
#include "fs/file-view.h"

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/*
 * Keep the original 2 MiB ABI window for the image, trampolines and initial mappings.
 */
constexpr uintptr_t kUserBase = 0x100000000;

/*
 * The low compatibility image aperture ends before the QEMU virt GIC's MMIO range.
 */
constexpr uintptr_t kCompatLowFirst   = 0x00200000;
constexpr uintptr_t kCompatLowEnd     = 0x08000000;
constexpr uintptr_t kCompatUserBase   = 0xc0000000;
constexpr size_t    kUserPage         = 4096;
constexpr unsigned  kPageEntries      = 512;
constexpr size_t    kNativeImageBytes = 32 * kUserPage;
constexpr uintptr_t kMapEnd           = kUserBase + 256 * kUserPage;
constexpr uintptr_t kUserEnd          = kUserBase + kPageEntries * kUserPage;
constexpr size_t    kUserAperture     = kUserEnd - kUserBase;

/*
 * compatibility executables can have gaps between segments due to the linker's page alignment.
 */
constexpr size_t kCompatImageBytes = 512 * 1024;

/*
 * Extended mappings and guarded native stacks use separate, sparse 1 GiB regions.
 */
constexpr uintptr_t kExtendedMapStart = 0x200000000ull;
constexpr uintptr_t kExtendedMapEnd   = kExtendedMapStart + (1ull << 30);
constexpr uintptr_t kNativeStackStart = kExtendedMapEnd;
constexpr uintptr_t kNativeStackEnd   = kNativeStackStart + (1ull << 30);

/**
 * @brief Permissions exposed by an installed user leaf.
 */
enum class MemoryAccess {
    /**
     * @brief Users cannot access this page.
     */
    NONE,

    /**
     * @brief Users can read the page.
     */
    READ_ONLY,

    /**
     * @brief Users can read and write the page.
     */
    READ_WRITE,

    /**
     * @brief Users can read and execute the page.
     */
    EXECUTE,
};

/**
 * @brief Native ABI window and sparse regions with an optional fourth translation level.
 */
class AddressSpace {
public:

    /**
     * @brief Current anonymous page charge for native mappings.
     */
    [[nodiscard]] unsigned AnonymousPages() const noexcept {
        return anonymous_pages_;
    }

    /**
     * @brief Changes the virtual address ceiling without revoking existing mappings.
     * @param bytes Caller limit rounded down to whole pages.
     */
    void SetLimit(uint64_t bytes) noexcept {
        limit_pages_ = bytes / kUserPage;
    }

    /**
     * @brief Limits future residency growth without revoking live translations.
     * @param bytes Soft ceiling in bytes, rounded down to whole user pages.
     */
    void SetResidentLimit(uint64_t bytes) noexcept {
        resident_limit_ = bytes / kUserPage;
    }

    /**
     * @brief Excludes compressed pages and file holes from the resident charge.
     * @param pages Number of additional valid translations required.
     * @return True for a reservation without backing or a charge within the limit.
     */
    [[nodiscard]] bool CanPopulate(size_t pages) const noexcept {
        const size_t live = mapped_pages_ - reserved_pages_ - packed_pages_;
        return !pages || (live < resident_limit_ && pages <= resident_limit_ - live);
    }

    /**
     * @brief Records that secondary CPUs may retain translations beyond a lease.
     */
    void PublishToWorker() noexcept {
        remote_tlb_ = true;
    }

    /**
     * @brief Binds a process slot to an ASID for the lifetime of the slot.
     * @param slot Zero-based index of the slot, assigned before the process can run.
     */
    void BindIdentifier(unsigned slot) noexcept;

    /**
     * @brief Installs shared kernel mappings and links the selected user aperture.
     * @param base Beginning of the native or compatibility user aperture.
     * @param imageBytes Page-aligned extent of the validated load segments.
     */
    void Initialize(uintptr_t base = kUserBase, size_t imageBytes = 0) noexcept;

    /**
     * @brief Returns the first address of the private user range.
     * @return User load base.
     */
    [[nodiscard]] uintptr_t UserBase() const noexcept {
        return base_;
    }

    /**
     * @brief Returns the exclusive end of the original ABI window.
     * @return Upper boundary for addresses in the initial image and mapping window.
     */
    [[nodiscard]] uintptr_t UserEnd() const noexcept {
        return base_ + kUserEnd - kUserBase;
    }

    /**
     * @brief Returns the first address for anonymous and private file mappings.
     * @return Beginning of the mmap region.
     */
    [[nodiscard]] uintptr_t MapStart() const noexcept {
        return map_start_;
    }

    /**
     * @brief Returns the exclusive end of the mmap region.
     * @return Upper boundary for private mappings.
     */
    [[nodiscard]] uintptr_t MapEnd() const noexcept {
        return base_ + kMapEnd - kUserBase;
    }

    /**
     * @brief Tests whether an interval belongs to one of the allocatable mapping regions.
     * @param address First byte of the interval.
     * @param length Interval length in bytes.
     * @return True when the interval is contained in a single mmap region.
     */
    [[nodiscard]] bool ContainsMapping(uintptr_t address, size_t length) const noexcept;

    /**
     * @brief Checks the address range of a restored user stack pointer.
     * @param address Potential stack pointer, possibly one byte beyond the top of the stack.
     * @return True for a supported user region.
     */
    [[nodiscard]] bool IsUserStackPointer(uintptr_t address) const noexcept;

    /**
     * @brief Returns all owned frames and clears the private table.
     */
    void Reset() noexcept;

    /**
     * @brief Shares a snapshot of the parent's pages, protecting writable mappings until written.
     * @param source Parent whose mappings are retained and write-protected as needed.
     * @return True once the snapshot is complete. On failure the destination is empty.
     * @pre CPU 0 has stopped other users of the parent address space.
     */
    [[nodiscard]] bool ShareFrom(AddressSpace& source) noexcept;

    /**
     * @brief Restores private write access to a copy-on-write page after a permission fault.
     * @param address User address reported by the CPU.
     * @param fault Permit reclaim on hardware faults only, never during a multi-page copy.
     * @return True once the write can be retried, or false for other faults or exhaustion.
     * @pre CPU 0 has stopped other users of this address space.
     */
    [[nodiscard]] bool ResolveCopyOnWrite(uintptr_t address, bool fault = false) noexcept;

    /**
     * @brief Replaces the user mappings with frames staged in a second address space.
     * @param staged Populated, inactive staging space. Its mappings are consumed.
     * @pre This address space is inactive. The caller must select the kernel root first.
     */
    void ReplaceWith(AddressSpace& staged) noexcept;

    /**
     * @brief Adds a shared alias and preserves the original file access ceiling.
     */
    [[nodiscard]] bool MapSharedFrame(
        uintptr_t    address,
        uintptr_t    frame,
        MemoryAccess access   = MemoryAccess::READ_WRITE,
        bool         mayWrite = true) noexcept;

    /**
     * @brief Retains a mutable inode while its mappings can be affected by truncation.
     * @param address Beginning of the existing mapping.
     * @param pages Page count including reservations past the current end.
     * @param inode File number, ignored for immutable system files.
     * @param offset Aligned file position of the first mapped page.
     * @return False if the reservation record could not be allocated.
     */
    [[nodiscard]] bool
    TrackFile(uintptr_t address, size_t pages, unsigned inode, size_t offset) noexcept;

    /**
     * @brief Reserves a shared file interval, retaining the inode until its last unmap.
     */
    [[nodiscard]] bool ReserveFile(
        uintptr_t    address,
        size_t       pages,
        unsigned     inode,
        size_t       offset,
        MemoryAccess access,
        bool         mayWrite) noexcept;

    /**
     * @brief Resolves an accessible file reservation or a compressed page.
     * @param address User address within the page.
     * @param write Request write access before returning.
     * @param fault Allow reclamation during a hardware fault.
     * @param forLock Permit residency of a hidden page without granting access to it.
     * @return True once the page has physical backing.
     */
    [[nodiscard]] bool ResolveDataPage(
        uintptr_t address,
        bool      write,
        bool      fault   = false,
        bool      forLock = false) noexcept;

    /**
     * @brief Applies a validated reclaim hint to a user mapping.
     */
    [[nodiscard]] int Advise(uintptr_t address, size_t length, uint64_t advice) noexcept;

    /**
     * @brief Changes the residency guarantee for a byte range rounded out to pages.
     * @param address First user byte, possibly unaligned.
     * @param length Number of bytes covered by the request.
     * @param lock True to populate and lock, false to release the guarantee.
     * @param budget Whole page allowance after registered buffer pins.
     * @return Zero on success or a negative error with lock ownership unchanged.
     */
    [[nodiscard]] int
    LockPages(uintptr_t address, size_t length, bool lock, size_t budget) noexcept;

    /**
     * @brief Counts distinct translations charged against the memory lock limit.
     * @return Number of pages locked by this address space.
     */
    [[nodiscard]] size_t LockedPages() const noexcept {
        return locked_pages_;
    }

    /**
     * @brief Indicates that memory accesses may require serialized page-table changes.
     */
    [[nodiscard]] bool NeedsPager() const noexcept {
        return views_ || packed_pages_;
    }

    /**
     * @brief Whether enough resident private pages are marked to try forming a pair.
     */
    [[nodiscard]] bool HasColdPair() const noexcept {
        return cold_pages_ >= 2;
    }

    /**
     * @brief Starts a new idle period only if a pair of ordinary anonymous pages exists.
     */
    [[nodiscard]] bool BeginIdleScan() noexcept {
        idle_cursor_ = MapStart();
        return anonymous_pages_ >= 2;
    }

    /**
     * @brief Attempts one automatic eviction from an entirely blocked process.
     */
    [[nodiscard]] uintptr_t ReclaimIdleFrame() noexcept;

    /**
     * @brief Returns one exclusive frame from a quiescent space, or zero without allocating.
     */
    [[nodiscard]] uintptr_t ReclaimColdFrame() noexcept;

    /**
     * @brief Invalidates whole pages lost on truncation while retaining their reservations.
     */
    void RevokeFilePages(unsigned inode, unsigned length) noexcept;

    [[nodiscard]] bool HasFileViews() const noexcept {
        return views_ != nullptr;
    }

    /**
     * @brief Returns the physical byte identity of a shared user mapping, or zero.
     */
    [[nodiscard]] uintptr_t SharedByte(uintptr_t address) const noexcept;

    /**
     * @brief Identifies a resident user page writable without a copy-on-write fault.
     * @param address User byte within the page.
     * @return Borrowed physical frame or zero if the translation cannot be pinned.
     */
    [[nodiscard]] uintptr_t WritableFrame(uintptr_t address) const noexcept;

    /**
     * @brief Physical backing policy for anonymous mappings and private file snapshots.
     */
    enum class Mapping {
        PRIVATE,
        ANONYMOUS,
        SHARED,
        LAZY_ANONYMOUS,
        DEFERRED
    };

    /**
     * @brief Claims a contiguous virtual range of initialized frames.
     * @param address Page-aligned address within the user range.
     * @param pages Number of pages to allocate.
     * @param access Requested access for all backed pages.
     * @param pastEnd Number of trailing file pages reserved without backing frames.
     * @param mode Whether to share writes across fork or defer private allocation.
     * @param reclaim Permit the scheduler to reclaim cold pages on a user mmap failure.
     * @param image Optional private segment bytes, with all remaining bytes zeroed.
     * @return True if all mappings were installed atomically.
     */
    [[nodiscard]] bool Map(
        uintptr_t         address,
        size_t            pages,
        MemoryAccess      access,
        size_t            pastEnd = 0,
        Mapping           mode    = Mapping::PRIVATE,
        bool              reclaim = false,
        const ImageRange* image   = nullptr) noexcept;

    /**
     * @brief Updates all backed leaves in one interval without replacing their data.
     * @param address Page-aligned beginning of an existing range.
     * @param pages Number of backed pages.
     * @param access New user permission.
     * @return Zero, a negative access error or a negative mapping error.
     */
    [[nodiscard]] int Protect(uintptr_t address, size_t pages, MemoryAccess access) noexcept;

    /**
     * @brief Classifies a faulting address reserved beyond a mapped file's end.
     * @param address User virtual address reported by the CPU.
     * @return True when an access must raise SIGBUS instead of SIGSEGV.
     */
    [[nodiscard]] bool IsPastFileEnd(uintptr_t address, bool write) const noexcept;

    /**
     * @brief Checks the whole msync range before any writeback or cache invalidation.
     * @param address Page-aligned starting address.
     * @param length Positive byte count, including any partial last page.
     * @param invalidate Reject a range containing a locked page.
     * @return Zero on success, a negative error on a hole or lock conflict.
     */
    [[nodiscard]] int CheckSync(uintptr_t address, size_t length, bool invalidate) const noexcept;

    /**
     * @brief Deletes all mappings in a page-aligned interval.
     * @param address First page to unmap.
     * @param pages Number of pages inside the user range.
     */
    void Unmap(uintptr_t address, size_t pages) noexcept;

    /**
     * @brief Removes one exclusively writable private leaf under a sole-thread lease.
     * @param address User address in the mmap window.
     * @param localPage Most recent page created during this exclusive lease, or zero.
     * @return False without modification when shared accounting may be necessary.
     */
    [[nodiscard]] bool TryUnmapPrivatePage(uintptr_t address, uintptr_t localPage) noexcept;

    /**
     * @brief Tests whether a checked interval is fully mapped with the requested access.
     * @param address First user byte.
     * @param length Length in bytes.
     * @param access Permission required for the operation.
     * @return True when the range is valid and every leaf permits the operation.
     */
    [[nodiscard]] bool Allows(uintptr_t address, size_t length, MemoryAccess access) const noexcept;

    /**
     * @brief Finds a contiguous run in the private mapping region.
     * @param pages Number of pages requested.
     * @return First free address in the range, or zero on exhaustion.
     */
    [[nodiscard]] uintptr_t FindFree(size_t pages) const noexcept;

    /**
     * @brief Imports a bounded string before passing it to a kernel parser.
     * @param address First user byte.
     * @param output Kernel destination with room for limit bytes.
     * @param limit Maximum byte count including the terminator.
     * @param tooLong Positive error number when the terminator is missing.
     * @return Zero or a negative error for inaccessible or overlong input.
     */
    [[nodiscard]] int ReadString(uintptr_t address, char* output, size_t limit, int tooLong)
        const noexcept;

    /**
     * @brief Copies bytes from checked user memory into a kernel buffer.
     * @param output Kernel destination with room for length bytes.
     * @param address Start of the user buffer.
     * @param length Length in bytes.
     * @return True when all bytes were copied.
     */
    [[nodiscard]] bool Read(void* output, uintptr_t address, size_t length) const noexcept;

    /**
     * @brief Acquires an aligned futex word while sibling users may update it.
     * @param address Address in the caller's stable page tables.
     * @param value Receives the indivisible load.
     * @return False for an unaligned or unreadable address.
     */
    [[nodiscard]] bool ReadFutexWord(uintptr_t address, uint32_t& value) const noexcept;

    /**
     * @brief Makes the entire range hardware-writable before committing a syscall's side effects.
     * @param address First byte of the user output range.
     * @param length Number of bytes to prepare.
     * @return True if all pages are writable, or false without modifying user data.
     * @pre CPU 0 has stopped other users of this address space.
     */
    [[nodiscard]] bool PrepareWrite(uintptr_t address, size_t length) noexcept;

    /**
     * @brief Copies kernel data to user memory, splitting shared pages before writing.
     * @param address Start of the user destination.
     * @param input Kernel source borrowed for the duration of the call.
     * @param length Length in bytes.
     * @param initializing True only to populate a new image before it can run.
     * @return True when all bytes were copied.
     * @pre CPU 0 has stopped other users of this address space.
     */
    [[nodiscard]] bool
    Write(uintptr_t address, const void* input, size_t length, bool initializing = false) noexcept;

    /**
     * @brief Copies data through hardware-writable mappings without changing any page tables.
     * @param address First user byte to write.
     * @param input Borrowed kernel source.
     * @param length Number of bytes to copy.
     * @return True when the entire range was already writable, or false before writing any bytes.
     */
    [[nodiscard]] bool WriteDirect(uintptr_t address, const void* input, size_t length)
        const noexcept;

    /**
     * @brief Publishes thread exit to an aligned futex without changing translations.
     */
    [[nodiscard]] bool ClearTidDirect(uintptr_t address) const noexcept;

    /**
     * @brief Probes a source without faulting it in while sibling CPUs are active.
     */
    [[nodiscard]] bool CanReadDirect(uintptr_t address, size_t length) const noexcept {
        return CheckAccess(address, length, MemoryAccess::READ_ONLY, false);
    }

    /**
     * @brief Copy into a resident private page without faulting or aliasing file storage.
     */
    [[nodiscard]] bool WritePrivatePage(uintptr_t address, const void* input, size_t length)
        const noexcept;

    /**
     * @brief Tests a destination without changing mappings while other threads run.
     */
    [[nodiscard]] bool CanWriteDirect(uintptr_t address, size_t length) const noexcept {
        return CheckAccess(address, length, MemoryAccess::READ_WRITE, false);
    }

    /**
     * @brief Selects this translation root with its process ASID.
     */
    void Activate() const noexcept;

private:

    /**
     * @brief Packs eligible pairs, optionally retaining one freed frame for the caller.
     */
    enum class Eviction : unsigned char {
        PAGEOUT,
        COLD,
        IDLE
    };
    uintptr_t PackCold(uintptr_t start, uintptr_t end, Eviction mode) noexcept;

    /**
     * @brief Uses free memory, local cold pages, then idle processes in that order.
     */
    [[nodiscard]] uintptr_t ClaimWithReclaim() noexcept;

    /**
     * @brief Restores one immutable compressed snapshot.
     */
    [[nodiscard]] bool RestorePage(uint64_t& entry, bool reclaim) noexcept;

    /**
     * @brief Removes a page's contribution to the reclaim counters.
     */
    void ForgetPage(uint64_t entry) noexcept;

    /**
     * @brief Removes one leaf in the embedded table before recycling its backing page.
     * @param address Aligned address in the initial user aperture.
     * @param remote True if any other CPU may have used this translation.
     */
    void UnmapLeaf(uintptr_t address, bool remote) noexcept;

    /**
     * @brief Finds an existing hardware leaf slot without allocating missing tables.
     * @param address User address.
     * @return Pointer to the descriptor, or null in an unmapped block.
     */
    [[nodiscard]] uint64_t*       Leaf(uintptr_t address) noexcept;
    [[nodiscard]] const uint64_t* Leaf(uintptr_t address) const noexcept;

    /**
     * @brief Allocates any missing tables for the supplied user address.
     * @param address Address in one of the valid user regions.
     * @return Leaf slot or null when there is no space for the table.
     */
    [[nodiscard]] uint64_t* EnsureLeaf(uintptr_t address) noexcept;

    /**
     * @brief Finds the exclusive bound of the user region containing an address.
     * @param address User address.
     * @return Exclusive bound, or zero outside the user regions.
     */
    [[nodiscard]] uintptr_t RegionEnd(uintptr_t address) const noexcept;

    /**
     * @brief Finds a free contiguous interval inside one region.
     * @param first Inclusive first address to scan.
     * @param end Exclusive region end.
     * @param pages Consecutive pages required.
     * @return Start address or zero when there is no fitting interval.
     */
    [[nodiscard]] uintptr_t FindRun(uintptr_t first, uintptr_t end, size_t pages) const noexcept;

    /**
     * @brief Shares one backed leaf or preserves an unbacked file page.
     * @param address Virtual page of the destination.
     * @param descriptor Parent leaf, write-protected when the frame becomes shared.
     * @return True once the target leaf is installed or skipped.
     */
    [[nodiscard]] bool ShareLeaf(uintptr_t address, uint64_t& descriptor) noexcept;

    /**
     * @brief Installs shared references for all regions without publishing a runnable child.
     * @param source Quiesced parent's address space.
     * @return True if all required table pages could be allocated.
     */
    [[nodiscard]] bool ShareLeaves(AddressSpace& source) noexcept;

    /**
     * @brief Checks an interval against logical or hardware access permissions.
     * @param address First user byte.
     * @param length Size of the interval in bytes.
     * @param access Required access throughout the interval.
     * @param allowCopyOnWrite True when a write can be resolved on CPU 0.
     * @return True when every page satisfies the requested permissions.
     */
    [[nodiscard]] bool CheckAccess(
        uintptr_t    address,
        size_t       length,
        MemoryAccess access,
        bool         allowCopyOnWrite) const noexcept;

    /**
     * @brief Copies bytes through the kernel alias after validating writable mappings.
     * @param address First destination byte.
     * @param input Kernel source.
     * @param length Number of bytes to copy.
     */
    void WriteMapped(uintptr_t address, const void* input, size_t length) const noexcept;

    /**
     * @brief Reclaims empty sparse tables after removing mappings.
     * @param address First unmapped page.
     * @param pages Number of pages removed from the region.
     */
    void PruneTables(uintptr_t address, size_t pages) noexcept;

    /**
     * @brief Private TTBR0 root.
     */
    alignas(kUserPage) uint64_t root_[kPageEntries];

    /**
     * @brief User L2 with one populated slot.
     */
    alignas(kUserPage) uint64_t middle_[kPageEntries];

    /**
     * @brief Private user pages.
     */
    alignas(kUserPage) uint64_t leaves_[kPageEntries];

    /**
     * @brief Optional eight-entry top level when the board exceeds the 39-bit window.
     */
    alignas(64) uint64_t top_[8];

    /**
     * @brief Selected user aperture, or zero before initialization.
     */
    uintptr_t base_;

    /**
     * @brief First mmap byte after every image segment, including uninitialized storage.
     */
    uintptr_t map_start_;

    /**
     * @brief Virtual pages charged, including reserved pages and file aliases.
     */
    size_t mapped_pages_;

    /**
     * @brief Unbacked file reservations excluded from the resident set.
     */
    size_t reserved_pages_ = 0;

    /**
     * @brief Resident virtual pages excluded from eviction by explicit memory locks.
     */
    size_t locked_pages_ = 0;

    /**
     * @brief Upper bound on mapped user pages.
     */
    size_t limit_pages_;

    /**
     * @brief Maximum resident user translations, including shared aliases.
     */
    size_t resident_limit_ = SIZE_MAX;

    /**
     * @brief Counts resident candidates and invalid compressed leaves independently.
     */
    unsigned cold_pages_;

    /**
     * @brief Number of pages currently held in compressed form.
     */
    unsigned packed_pages_;

    /**
     * @brief Ordinary private anonymous mappings, including compressed leaves.
     */
    unsigned anonymous_pages_;

    /**
     * @brief Virtual address at which background scanning resumes.
     */
    uintptr_t idle_cursor_;

    /**
     * @brief Next page to examine during repeated allocation pressure.
     */
    uintptr_t reclaim_cursor_;

    /**
     * @brief Dedicated or shared process tag, or zero for inactive exec staging.
     */
    uint16_t identifier_;

    /**
     * @brief Monotonic for this image until Reset flushes the entire address space.
     */
    bool remote_tlb_;

    /**
     * @brief Mutable file reservations for shared aliases and private snapshots.
     */
    FileView* views_;
};

/**
 * @brief Cumulative page events, serialized by the boot scheduler.
 */
struct PagingStatistics {
    /**
     * @brief Cumulative page compression count.
     */
    unsigned packed_;

    /**
     * @brief Cumulative page restoration count.
     */
    unsigned restored_;

    /**
     * @brief Reclaims triggered by allocation pressure.
     */
    unsigned pressure_;

    /**
     * @brief Reclaims involving another address space.
     */
    unsigned remote_;

    /**
     * @brief Pages compressed by background scanning.
     */
    unsigned automatic_;

    /**
     * @brief Counter ticks spent on remote reclamation.
     */
    uint64_t remote_ticks_;
};

inline constinit PagingStatistics g_paging{};

/**
 * @brief Turns on EL1 address translation using the kernel root.
 */
void InitializeMemory() noexcept;

/**
 * @brief Installs the previously prepared kernel translation tables on this CPU.
 */
void InitializeCpuMemory() noexcept;

/**
 * @brief Restores the kernel-only translation root.
 */
void ActivateKernelMemory() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
