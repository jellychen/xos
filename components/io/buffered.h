/**
 * @file buffered.h
 * @brief Defines readable, writable, and seekable read/write buffer types.
 */

#ifndef NXR_IO_BUFFERED_H
#define NXR_IO_BUFFERED_H

#include "buffered-stream.h"

namespace XOS::IO {

/**
 * @brief Selects the directions exposed by a binary buffer.
 * @tparam Readable Whether the wrapper allows reads.
 * @tparam Writable Whether the wrapper allows writes.
 */
template <bool Readable, bool Writable>
class Buffered final : public BufferedStream {
public:

    /**
     * @brief Wrap a compatible binary stream with a fixed buffer capacity.
     * @param raw Owned underlying binary stream.
     * @param capacity Positive buffer capacity in bytes.
     * @throws std::invalid_argument If the stream capabilities or capacity are incompatible.
     */
    explicit Buffered(std::unique_ptr<BinaryIOBase> raw, std::size_t capacity = kDefaultBufferSize)
        : BufferedStream(std::move(raw), capacity, Readable, Writable) {
    }
};

/**
 * @brief Adds read-ahead to a readable stream.
 */
using BufferedReader = Buffered<true, false>;

/**
 * @brief Adds write buffering to a writable stream.
 */
using BufferedWriter = Buffered<false, true>;

/**
 * @brief Buffers reads and writes over one seekable binary stream.
 */
using BufferedRandom = Buffered<true, true>;

}  // namespace XOS::IO

#endif  // NXR_IO_BUFFERED_H
