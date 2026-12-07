/**
 * @file runtime.cc
 * @brief Memory intrinsics emitted by Clang for freestanding aggregate copies.
 */

#include <stddef.h>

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
    auto* output = static_cast<volatile unsigned char*>(destination);
    for (size_t index = 0; index < count; ++index) {
        output[index] = static_cast<unsigned char>(value);
    }
    return destination;
}
