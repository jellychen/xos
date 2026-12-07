/**
 * @file result.h
 * @brief Declares the owned result of a one-shot codec call.
 */

#ifndef NXR_COMPONENTS_ZLIB_RESULT_H
#define NXR_COMPONENTS_ZLIB_RESULT_H

#include "zlib-base.h"

#include <memory>

namespace XOS::Zlib {

/**
 * @brief Holds the output bytes and optional engine metadata.
 */
struct Result {
    /**
     * @brief Owned output bytes.
     */
    Buffer buffer_;

    /**
     * @brief Closed engine retaining BytesWritten when info was requested, otherwise null.
     */
    std::unique_ptr<ZlibBase> engine_;
};

}  // namespace XOS::Zlib

#endif
