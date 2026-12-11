/**
 * @file raster-pages.cc
 * @brief Transfers cached private raster pages without changing the destination address.
 */

#include "raster-pages.h"

#include <array>
#include <cstring>

#include <mach/mach.h>
#include <sys/mman.h>

/*
 * vm_copy is available on both Apple desktop and mobile SDKs. Its address type is
 * pointer-sized. The caller owns every destination byte, including full copied pages.
 */
namespace XOS::Picasso::Detail {
namespace {

/**
 * @brief Minimum pixel payload that amortizes mapping setup and later page faults.
 */
constexpr std::size_t kMinimumBytes = 1024 * 1024;

/**
 * @brief Locates a sparsely written destination page to keep it directly writable.
 * @param address Page-aligned destination base.
 * @param bytes Total bytes in complete pages.
 * @param page Host page size.
 * @return One-based page index, or zero when the hint is unavailable or ambiguous.
 */
std::size_t FindWritablePage(vm_address_t address, std::size_t bytes, std::size_t page) noexcept {
    std::array<char, 1024> flags;
    const auto             pages = bytes / page;
    if (pages > flags.size() ||
        mincore(reinterpret_cast<void*>(address), bytes, flags.data()) != 0) {
        return 0;
    }
    std::size_t found = 0;
    for (std::size_t i = 0; i < pages; ++i) {
        if (flags[i] & MINCORE_COPIED) {
            if (found) {
                return 0;
            }
            found = i + 1;
        }
    }
    return found;
}

}

/**
 * @brief Selects the host page size only for allocations large enough for page transfer.
 * @param words Visible native pixel count.
 * @return Native page alignment or the usual SIMD alignment.
 */
std::size_t RasterPageAlignment(std::size_t words) noexcept {
    return words >= kMinimumBytes / sizeof(std::uint32_t) ? vm_page_size : 64;
}

/**
 * @brief Copies a page-aligned prefix and transfers the final partial page byte-for-byte.
 * @param input Packed private source words.
 * @param output Independent private destination of equal length.
 * @param probes Counts transfers between optional sampling of the destination mapping.
 * @param writablePage One-based hint for a frequently edited destination page.
 * @return Whether the complete transfer succeeded.
 */
bool CopyRasterPages(
    std::span<const std::uint32_t> input,
    std::span<std::uint32_t>       output,
    unsigned&                      probes,
    std::size_t&                   writablePage) noexcept {
    const auto size        = input.size_bytes();
    const auto page        = static_cast<std::size_t>(vm_page_size);
    const auto source      = reinterpret_cast<vm_address_t>(input.data());
    const auto destination = reinterpret_cast<vm_address_t>(output.data());
    if (size < kMinimumBytes || input.size() != output.size() ||
        (source | destination) % page != 0) {
        return false;
    }
    const auto prefix = size - size % page;

    /*
     * A write through an old pointer can create a private page in a large shared
     * mapping. Keep that page writable and transfer the ranges on either side.
     * The hint only chooses a copy method. Every visible byte is always restored.
     */
    if ((++probes % (writablePage ? 128 : 8)) == 0) {
        writablePage = FindWritablePage(destination, prefix, page);
    }
    if (writablePage && writablePage <= prefix / page) {
        const auto offset = (writablePage - 1) * page;
        const auto end    = offset + page;
        if ((offset && vm_copy(mach_task_self(), source, offset, destination) != KERN_SUCCESS) ||
            (end < prefix &&
             vm_copy(mach_task_self(), source + end, prefix - end, destination + end) !=
                 KERN_SUCCESS)) {
            return false;
        }
        std::memcpy(
            output.data() + offset / sizeof(std::uint32_t),
            input.data() + offset / sizeof(std::uint32_t),
            page);
    } else if (vm_copy(mach_task_self(), source, prefix, destination) != KERN_SUCCESS) {
        return false;
    }
    if (prefix != size) {
        std::memcpy(
            output.data() + prefix / sizeof(std::uint32_t),
            input.data() + prefix / sizeof(std::uint32_t),
            size - prefix);
    }
    return true;
}

}
