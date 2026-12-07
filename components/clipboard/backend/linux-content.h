/**
 * @file linux-content.h
 * @brief Shares GDK content conversion between the Linux clipboard and drag adapters.
 */

#ifndef XOS_CLIPBOARD_LINUX_CONTENT_H
#define XOS_CLIPBOARD_LINUX_CONTENT_H

#include "../clipboard.h"

#include <gdk/gdk.h>

#include <chrono>

namespace XOS::Clipboard::Detail {

/**
 * @brief Total time budget for reading the representations of one native offer.
 */
inline constexpr auto kTransferTimeout = std::chrono::seconds(5);

/**
 * @brief Check that the current thread can call the GTK native clipboard API.
 * @return True when it can access GDK clipboard objects.
 */
[[nodiscard]] bool IsGtkThread() noexcept;

/**
 * @brief Construct a provider advertising every available representation at once.
 * @param data Borrowed payload. The provider retains its own bytes.
 * @return A reference to a new content provider, or null for an empty item.
 */
[[nodiscard]] GdkContentProvider* MakeContentProvider(const Data& data);

/**
 * @brief Drain one asynchronous native stream without blocking its producer's event loop.
 * @param stream Borrowed open GIO input stream.
 * @param mime MIME name of the stream.
 * @param data Destination item holding any representations read so far.
 * @param deadline Time by which the entire offer must be read.
 * @return Success, a size error, or a native I/O error.
 */
[[nodiscard]] std::error_code ReadStream(
    GInputStream*                         stream,
    std::string_view                      mime,
    Data&                                 data,
    std::chrono::steady_clock::time_point deadline);

}  // namespace XOS::Clipboard::Detail

#endif  // XOS_CLIPBOARD_LINUX_CONTENT_H
