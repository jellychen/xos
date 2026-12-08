/**
 * @file mmu.h
 * @brief AArch64 page tables and checked access to process memory.
 */

#ifndef MINIOS_ARCH_ARM64_MMU_H
#define MINIOS_ARCH_ARM64_MMU_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

// One 2 MiB user range per process. Executable image, stacks and mmap use disjoint subranges.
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
 * @brief Three translation levels with one private L3 table covering the user range.
 */
class AddressSpace {
public:

    /**
     * @brief Binds a process slot to an ASID for the lifetime of the slot.
     * @param identifier Unique nonzero eight-bit identifier assigned before the slot can run.
     */
    void BindIdentifier(uint8_t identifier) noexcept;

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
     * @brief Returns the exclusive end of the private user range.
     * @return Upper boundary for user addresses.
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
     * @brief Returns all owned frames and clears the private table.
     */
    void Reset() noexcept;

    /**
     * @brief Copies the source's user memory and permissions into an empty fork address space.
     * @param source Existing source mappings, which remain unchanged.
     * @return True after copying all pages. On failure the destination has no user mappings.
     */
    [[nodiscard]] bool CopyFrom(const AddressSpace& source) noexcept;

    /**
     * @brief Replaces the user mappings with frames staged in a second address space.
     * @param staged Populated, inactive staging space. Its mappings are consumed.
     * @pre This address space is inactive. The caller must select the kernel root first.
     */
    void ReplaceWith(AddressSpace& staged) noexcept;

    /**
     * @brief Claims a contiguous virtual range of cleared frames.
     * @param address Page-aligned address within the user range.
     * @param pages Number of pages to allocate.
     * @param access Requested access for all backed pages.
     * @param pastEnd Number of trailing file pages reserved without backing frames.
     * @return True if all mappings were installed atomically.
     */
    [[nodiscard]] bool
    Map(uintptr_t address, size_t pages, MemoryAccess access, size_t pastEnd = 0) noexcept;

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
     * @brief Copies kernel data to checked user memory.
     * @param address Start of the user destination.
     * @param input Kernel source borrowed for the duration of the call.
     * @param length Length in bytes.
     * @param initializing True only to populate a new image before it can run.
     * @return True when all bytes were copied.
     */
    [[nodiscard]] bool
    Write(uintptr_t address, const void* input, size_t length, bool initializing = false) noexcept;

    /**
     * @brief Selects this translation root with its process ASID.
     */
    void Activate() const noexcept;

private:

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
     * @brief Stable process slot ASID, or zero for the inactive exec staging space.
     */
    uint8_t identifier_;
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
