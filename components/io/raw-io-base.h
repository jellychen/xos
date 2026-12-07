/**
 * @file raw-io-base.h
 * @brief Defines binary streams with unbuffered, short-transfer semantics.
 */

#ifndef NXR_IO_RAW_IO_BASE_H
#define NXR_IO_RAW_IO_BASE_H

#include "binary-io-base.h"

namespace XOS::IO {

/**
 * @brief Base for unbuffered sources and sinks with at most one operation on a bounded Read.
 */
class RawIOBase : public BinaryIOBase {
public:

    /**
     * @brief Perform a single bounded read or consume through EOF.
     * @param size Maximum bytes or kReadAll.
     * @return Bytes read, or an error including would-block.
     */
    [[nodiscard]] Result<Bytes> Read(std::size_t size = kReadAll) override {
        return size == kReadAll ? BinaryIOBase::Read(size) : Read1(size);
    }
};

}  // namespace XOS::IO

#endif  // NXR_IO_RAW_IO_BASE_H
