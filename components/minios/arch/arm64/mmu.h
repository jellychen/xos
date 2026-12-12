/**
 * @file mmu.h
 * @brief AArch64 page tables and checked access to process memory.
 */

#ifndef MINIOS_ARCH_ARM64_MMU_H
#define MINIOS_ARCH_ARM64_MMU_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

// Keep the original 2 MiB ABI window for the image, trampolines and initial mappings.
constexpr uintptr_t kUserBase = 0x100000000;
// The low Linux image aperture ends before the QEMU virt GIC's MMIO range.
constexpr uintptr_t kCompatLowFirst = 0x00200000;
constexpr uintptr_t kCompatLowEnd   = 0x08000000;
constexpr uintptr_t kCompatUserBase = 0xc0000000;
constexpr size_t    kUserPage       = 4096;
constexpr unsigned  kPageEntries    = 512;
constexpr uintptr_t kImageEnd       = kUserBase + 32 * kUserPage;
constexpr uintptr_t kMapStart       = kImageEnd;
constexpr uintptr_t kMapEnd         = kUserBase + 256 * kUserPage;
constexpr uintptr_t kUserEnd        = kUserBase + kPageEntries * kUserPage;
constexpr size_t    kUserAperture   = kUserEnd - kUserBase;
// Linux executables can have gaps between segments due to the linker's page alignment.
constexpr size_t kCompatImageBytes = 512 * 1024;

// Extended mappings and guarded native stacks use separate, sparse 1 GiB regions.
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
 * @brief Three translation levels with the original ABI window and sparse extended regions.
 */
class AddressSpace {
public:
    /**
     * @brief Changes the virtual address ceiling without revoking existing mappings.
     * @param bytes Caller limit rounded down to whole pages.
     */
    void SetLimit(uint64_t bytes) noexcept {
        limit_pages_ = bytes / kUserPage;
    }


    /**
     * @brief Binds a process slot to an ASID for the lifetime of the slot.
     * @param slot Zero-based index of the slot, assigned before the process can run.
     */
    void BindIdentifier(unsigned slot) noexcept;

    /**
     * @brief Installs shared kernel mappings and links the selected user aperture.
     * @param base Beginning of the native or Linux user aperture.
     */
    void Initialize(uintptr_t base = kUserBase) noexcept;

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
        return base_ + (base_ == kUserBase ? kMapStart - kUserBase : kCompatImageBytes);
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
     * @return True once the write can be retried, or false for other faults or exhaustion.
     * @pre CPU 0 has stopped other users of this address space.
     */
    [[nodiscard]] bool ResolveCopyOnWrite(uintptr_t address) noexcept;

    /**
     * @brief Replaces the user mappings with frames staged in a second address space.
     * @param staged Populated, inactive staging space. Its mappings are consumed.
     * @pre This address space is inactive. The caller must select the kernel root first.
     */
    void ReplaceWith(AddressSpace& staged) noexcept;

    /**
     * @brief Adds a shared alias and preserves the original file access ceiling.
     */
    [[nodiscard]] bool MapSharedFrame(uintptr_t address, uintptr_t frame,
        MemoryAccess access = MemoryAccess::READ_WRITE, bool mayWrite = true) noexcept;

    /** @brief Returns the physical byte identity of a shared user mapping, or zero. */
    [[nodiscard]] uintptr_t SharedByte(uintptr_t address) const noexcept;

    /** @brief Physical backing policy for anonymous mappings and private file snapshots. */
    enum class Mapping {
        PRIVATE,
        SHARED,
        DEFERRED
    };

    /**
     * @brief Claims a contiguous virtual range of cleared frames.
     * @param address Page-aligned address within the user range.
     * @param pages Number of pages to allocate.
     * @param access Requested access for all backed pages.
     * @param pastEnd Number of trailing file pages reserved without backing frames.
     * @param mode Whether to share writes across fork or defer private allocation.
     * @return True if all mappings were installed atomically.
     */
    [[nodiscard]] bool Map(
        uintptr_t    address,
        size_t       pages,
        MemoryAccess access,
        size_t       pastEnd = 0,
        Mapping      mode    = Mapping::PRIVATE) noexcept;

    /**
     * @brief Updates all backed leaves in one interval without replacing their data.
     * @param address Page-aligned beginning of an existing range.
     * @param pages Number of backed pages.
     * @param access New user permission.
     * @return True only when the complete interval was mapped.
     */
    [[nodiscard]] bool Protect(uintptr_t address, size_t pages, MemoryAccess access) noexcept;

    /**
     * @brief Classifies a faulting address reserved beyond a mapped file's end.
     * @param address User virtual address reported by the CPU.
     * @return True when an access must raise SIGBUS instead of SIGSEGV.
     */
    [[nodiscard]] bool IsPastFileEnd(uintptr_t address) const noexcept;

    /**
     * @brief Deletes all mappings in a page-aligned interval.
     * @param address First page to unmap.
     * @param pages Number of pages inside the user range.
     */
    void Unmap(uintptr_t address, size_t pages) noexcept;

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
     * @brief Copies bytes from checked user memory into a kernel buffer.
     * @param output Kernel destination with room for length bytes.
     * @param address Start of the user buffer.
     * @param length Length in bytes.
     * @return True when all bytes were copied.
     */
    [[nodiscard]] bool Read(void* output, uintptr_t address, size_t length) const noexcept;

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

    /** @brief Tests a destination without changing mappings while other threads run. */
    [[nodiscard]] bool CanWriteDirect(uintptr_t address, size_t length) const noexcept {
        return CheckAccess(address, length, MemoryAccess::READ_WRITE, false);
    }

    /**
     * @brief Selects this translation root with its process ASID.
     */
    void Activate() const noexcept;

private:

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
     * @brief Selected user aperture, or zero before initialization.
     */
    uintptr_t base_;
    /**
     * @brief Virtual pages charged, including reserved pages and file aliases.
     */
    size_t mapped_pages_;
    size_t limit_pages_;

    /**
     * @brief Dedicated or shared process tag, or zero for inactive exec staging.
     */
    uint16_t identifier_;
};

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
