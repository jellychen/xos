/**
 * @file runtime.cc
 * @brief Memory intrinsics emitted by Clang for freestanding aggregate copies.
 */

#include <stddef.h>
#include <stdint.h>

namespace {

/**
 * @brief Aligned native words may alias any object in these freestanding memory intrinsics.
 * @details Volatile accesses prevent loop recognition from calling the intrinsic recursively.
 */
typedef uintptr_t Word __attribute__((__may_alias__));

/**
 * @brief Tests natural alignment before accessing a native word on strict-alignment CPUs.
 * @param address First byte of a potential word.
 * @return True for a naturally aligned address.
 */
bool IsAligned(const volatile void* address) noexcept {
    return (reinterpret_cast<uintptr_t>(address) & (sizeof(Word) - 1)) == 0;
}

}  // namespace

/**
 * @brief Copies bytes between nonoverlapping ranges.
 * @param destination Writable range.
 * @param source Readable range.
 * @param count Number of bytes in both ranges.
 * @return The original destination pointer.
 */
extern "C" void* memcpy(void* destination, const void* source, size_t count) noexcept {
    auto*       output = static_cast<volatile unsigned char*>(destination);
    const auto* input  = static_cast<const unsigned char*>(source);
    if (count >= sizeof(Word) && IsAligned(input) && IsAligned(output)) {
        auto*        words       = reinterpret_cast<volatile Word*>(output);
        const auto*  sourceWords = reinterpret_cast<const volatile Word*>(input);
        const size_t length      = count / sizeof(Word);
        for (size_t index = 0; index < length; ++index) {
            words[index] = sourceWords[index];
        }
        output += length * sizeof(Word);
        input += length * sizeof(Word);
        count %= sizeof(Word);
    }
    for (size_t index = 0; index < count; ++index) {
        output[index] = input[index];
    }
    return destination;
}

/**
 * @brief Fills a range with an eight-bit value.
 * @param destination Writable range.
 * @param value Integer converted to the byte to store.
 * @param count Number of bytes to initialize.
 * @return The original destination pointer.
 */
extern "C" void* memset(void* destination, int value, size_t count) noexcept {
    auto*      output = static_cast<volatile unsigned char*>(destination);
    const auto byte   = static_cast<unsigned char>(value);
    if (count >= sizeof(Word)) {
        while (!IsAligned(output)) {
            *output++ = byte;
            --count;
        }
        const Word   pattern = (UINTPTR_MAX / 255) * byte;
        auto*        words   = reinterpret_cast<volatile Word*>(output);
        const size_t length  = count / sizeof(Word);
        for (size_t index = 0; index < length; ++index) {
            words[index] = pattern;
        }
        output += length * sizeof(Word);
        count %= sizeof(Word);
    }
    for (size_t index = 0; index < count; ++index) {
        output[index] = byte;
    }
    return destination;
}

#if defined(__arm__)
/**
 * @brief Implements the ARM EABI helper for copying a nonoverlapping byte range.
 * @param destination Writable range.
 * @param source Readable range.
 * @param count Byte count.
 */
extern "C" void __aeabi_memcpy(void* destination, const void* source, size_t count) noexcept {
    memcpy(destination, source, count);
}

/**
 * @brief Copies a four-byte-aligned range for ARM EABI callers.
 * @param destination Aligned writable range.
 * @param source Aligned nonoverlapping source.
 * @param count Byte count, including any unaligned tail.
 */
extern "C" void __aeabi_memcpy4(void* destination, const void* source, size_t count) noexcept {
    memcpy(destination, source, count);
}

/**
 * @brief Copies an eight-byte-aligned range for ARM EABI callers.
 * @param destination Aligned writable range.
 * @param source Aligned nonoverlapping source.
 * @param count Byte count, including any unaligned tail.
 */
extern "C" void __aeabi_memcpy8(void* destination, const void* source, size_t count) noexcept {
    memcpy(destination, source, count);
}

/**
 * @brief Clears an arbitrary byte range for ARM EABI callers.
 * @param destination Writable range.
 * @param count Byte count.
 */
extern "C" void __aeabi_memclr(void* destination, size_t count) noexcept {
    memset(destination, 0, count);
}

/**
 * @brief Clears four-byte-aligned object storage requested by the ARM compiler.
 */
extern "C" void __aeabi_memclr4(void* destination, size_t count) noexcept {
    memset(destination, 0, count);
}

/**
 * @brief Implements the ARM EABI aligned-clear helper used for user page frames.
 * @param destination Writable, eight-byte-aligned range.
 * @param count Byte count.
 */
extern "C" void __aeabi_memclr8(void* destination, size_t count) noexcept {
    memset(destination, 0, count);
}
#endif
