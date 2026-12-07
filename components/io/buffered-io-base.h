/**
 * @file buffered-io-base.h
 * @brief Declares buffered-stream use, including access to the underlying stream.
 */

#ifndef NXR_IO_BUFFERED_IO_BASE_H
#define NXR_IO_BUFFERED_IO_BASE_H

#include "binary-io-base.h"

#include <memory>

namespace XOS::IO {

/**
 * @brief Base for binary buffers that may wrap another stream.
 */
class BufferedIOBase : public BinaryIOBase {
public:

    /**
     * @brief Borrow the wrapped stream if available.
     * @return Borrowed stream valid while the wrapper owns it, or null.
     */
    [[nodiscard]] virtual BinaryIOBase* GetRaw() noexcept {
        return nullptr;
    }

    /**
     * @brief Release the underlying stream and disarm the wrapper.
     * @return Owned stream or a stream error.
     */
    [[nodiscard]] virtual Result<std::unique_ptr<BinaryIOBase>> Detach() {
        return Result<std::unique_ptr<BinaryIOBase>>::Failure(Unavailable());
    }

    /**
     * @brief Inspect immediately available bytes without advancing the cursor.
     * @return Owned copy of buffered bytes or an error.
     */
    [[nodiscard]] virtual Result<Bytes> Peek() {
        return Result<Bytes>::Failure(Unavailable());
    }
};

}  // namespace XOS::IO

#endif  // NXR_IO_BUFFERED_IO_BASE_H
