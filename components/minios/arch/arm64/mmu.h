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
constexpr uintptr_t kUserBase    = 0x100000000;
constexpr size_t    kUserPage    = 4096;
constexpr unsigned  kPageEntries = 512;
constexpr uintptr_t kImageEnd    = kUserBase + 32 * kUserPage;
constexpr uintptr_t kMapStart    = kImageEnd;
constexpr uintptr_t kMapEnd      = kUserBase + 256 * kUserPage;
constexpr uintptr_t kUserEnd     = kUserBase + kPageEntries * kUserPage;

/**
 * @brief Permissions exposed by an installed user leaf.
 */
enum class MemoryAccess {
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
     * @brief Installs the shared kernel mappings and links the empty user tables.
     */
    void Initialize() noexcept;

    /**
     * @brief Returns all owned frames and clears the private table.
     */
    void Reset() noexcept;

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
     * @param access Requested access for all pages.
     * @return True if all mappings were installed atomically.
     */
    [[nodiscard]] bool Map(uintptr_t address, size_t pages, MemoryAccess access) noexcept;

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
     * @brief Finds a contiguous run in the anonymous-mapping region.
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
     * @brief Selects this translation root and invalidates local stale translations.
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
};

/**
 * @brief Turns on EL1 address translation using the kernel root.
 */
void InitializeMemory() noexcept;

/**
 * @brief Restores the kernel-only translation root.
 */
void ActivateKernelMemory() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
