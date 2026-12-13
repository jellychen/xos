/**
 * @file elf-span.h
 * @brief Private ELF64 span representation.
 */

#ifndef MINIOS_USER_ELF_SPAN_H
#define MINIOS_USER_ELF_SPAN_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail::Elf {

/**
 * @brief Bounds-checked byte span in the file or the loaded image.
 */
struct Span {
    /**
     * @brief First byte of the borrowed image.
     */
    unsigned char* data_;

    /**
     * @brief Accessible byte extent from the base.
     */
    size_t size_;

    template <typename T>
    T* At(uint64_t offset, size_t count = 1) const noexcept {
        if (offset % alignof(T) || offset > size_ || count > (size_ - offset) / sizeof(T)) {
            return nullptr;
        }

        return reinterpret_cast<T*>(data_ + offset);
    }
};

}  // namespace XOS::MiniOS::Detail::Elf

#endif
