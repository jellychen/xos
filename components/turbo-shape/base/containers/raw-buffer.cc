/**
 * @file raw-buffer.cc
 * @brief Raw buffer for geometry primitives.
 */

#include "raw-buffer.h"

namespace XOS::TS::Base {

/**
 * @brief Initializes the raw buffer from the supplied parameters.
 * @param size Number of elements.
 */
RawBuffer::RawBuffer(size_t size) {
    buffer_.resize(size);
}

/**
 * @brief Reports the size of the raw buffer.
 * @return Current number of elements.
 */
size_t RawBuffer::Size() const {
    return buffer_.size();
}

/**
 * @brief Accesses the underlying data buffer.
 * @return Borrowed data pointer invalidated by reallocation or destruction.
 */
void* RawBuffer::Buffer() {
    return (void*)buffer_.data();
}

}
