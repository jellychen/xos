/**
 * @file io.cc
 * @brief Ordered compatibility little-endian MMIO accessors.
 */

#include "compat/driver/include/driver/io.h"

namespace {

/**
 * @brief Orders device access relative to surrounding memory operations.
 */
void Barrier() noexcept {
#if defined(MINIOS_ARM_VERSATILE)
    asm volatile("mcr p15, 0, %0, c7, c10, 5" : : "r"(0u) : "memory");
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

/**
 * @brief Converts between CPU and register byte order.
 */
u32 LittleEndian(u32 value) noexcept {
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    return __builtin_bswap32(value);
#else
    return value;
#endif
}

}  // namespace

extern "C" u32 readl(const volatile void* address) {
    const u32 value = *static_cast<const volatile u32*>(address);
    Barrier();
    return LittleEndian(value);
}

extern "C" void writel(u32 value, volatile void* address) {
    Barrier();
    *static_cast<volatile u32*>(address) = LittleEndian(value);
}

extern "C" u8 readb(const volatile void* address) {
    const u8 value = *static_cast<const volatile u8*>(address);
    Barrier();
    return value;
}

extern "C" void writeb(u8 value, volatile void* address) {
    Barrier();
    *static_cast<volatile u8*>(address) = value;
}

extern "C" u16 readw(const volatile void* address) {
    const auto value = *static_cast<const volatile u16*>(address);
    Barrier();
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    return __builtin_bswap16(value);
#else
    return value;
#endif
}

extern "C" void writew(u16 value, volatile void* address) {
    Barrier();
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    value = __builtin_bswap16(value);
#endif
    *static_cast<volatile u16*>(address) = value;
}
