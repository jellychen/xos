/**
 * @file raw-buffer.h
 * @brief Raw buffer for geometry primitives.
 */

#ifndef TS_BASE_CONTAINERS_RAW_BUFFER_H
#define TS_BASE_CONTAINERS_RAW_BUFFER_H

#include "base/require.h"
#include "noncopyable.h"

namespace XOS::TS::Base {

/**
 * @brief Raw buffer for geometry.
 */
class RawBuffer final : public Noncopyable {
public:

    /**
     * @brief Initializes the raw buffer from the supplied parameters.
     * @param size Number of elements.
     */
    RawBuffer(size_t size);

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    RawBuffer* GetPtr() {
        return this;
    }

    /**
     * @brief Reports the size of the raw buffer.
     * @return Current number of elements.
     */
    size_t Size() const;

    /**
     * @brief Accesses the underlying data buffer.
     * @return Borrowed data pointer invalidated by reallocation or destruction.
     */
    void* Buffer();

private:

    /**
     * @brief Buffer in storage order.
     */
    std::vector<unsigned char> buffer_;
};

}

#endif
