/**
 * @file system-support.h
 * @brief Detects the target's ability to expose embedded files as C++20 views.
 */

#ifndef XOS_INCLUDE_BLOB_SYSTEM_SUPPORT_H
#define XOS_INCLUDE_BLOB_SYSTEM_SUPPORT_H

#include "../../common/types/system-support.h"

/*
 * Keep the query available on freestanding targets that lack the view headers.
 * The compiler's target library determines support even during cross compilation.
 */
#if __has_include(<version>) && __has_include(<span>) && __has_include(<string_view>) && \
    __has_include(<cstddef>) && __has_include(<climits>) && __has_include(<cstdint>)
#include <climits>
#include <cstdint>
#include <version>

#if defined(__cpp_lib_span) && defined(__cpp_lib_string_view) && defined(__cpp_lib_byte)
#define XOS_INCLUDE_BLOB_HAS_VIEWS 1
#endif
#endif

#ifndef XOS_INCLUDE_BLOB_HAS_VIEWS
#define XOS_INCLUDE_BLOB_HAS_VIEWS 0
#endif

#if XOS_INCLUDE_BLOB_HAS_VIEWS && defined(PTRDIFF_MAX) && CHAR_BIT == 8 && \
    !defined(XOS_INCLUDE_BLOB_DISABLED)
#define XOS_INCLUDE_BLOB_SUPPORTED 1
#else
#define XOS_INCLUDE_BLOB_SUPPORTED 0
#endif

namespace XOS::IncludeBlob {

/**
 * @brief Queries embedded file support without opening a file or executing a target probe.
 * @return SUPPORTED for enabled builds with eight-bit bytes and the required standard views,
 *         or UNSUPPORTED otherwise.
 */
[[nodiscard]] constexpr SystemSupport IsCurrentSystemSupported() noexcept {
    return XOS_INCLUDE_BLOB_SUPPORTED ? SystemSupport::SUPPORTED : SystemSupport::UNSUPPORTED;
}

}

#endif  // XOS_INCLUDE_BLOB_SYSTEM_SUPPORT_H
