/**
 * @file clipboard.h
 * @brief Exposes the system clipboard and its portable transfer data.
 */

#ifndef XOS_CLIPBOARD_CLIPBOARD_H
#define XOS_CLIPBOARD_CLIPBOARD_H

#include "data.h"
#include "system-support.h"

#include <common/types/result.h>

#include <functional>

namespace XOS::Clipboard {

/**
 * @brief Owned clipboard item or the error returned by its backend.
 */
using ReadResult = Common::Result<Data, std::error_code>;

/**
 * @brief Owned plain text, an absent text representation, or a clipboard error.
 */
using TextResult = Common::Result<std::optional<std::string>, std::error_code>;

/**
 * @brief Completions for MIME reads, plain-text reads, and writes.
 */
using ReadCallback  = std::function<void(ReadResult)>;
using TextCallback  = std::function<void(TextResult)>;
using WriteCallback = std::function<void(std::error_code)>;

/**
 * @brief Read current system clipboard data.
 * @details Calls are thread-safe. Run on the host UI thread during a user paste action on
 *          platforms that require a native event context. Concurrent or reentrant operations
 *          return device_or_resource_busy. A successful empty item has no readable formats.
 * @param mime Optional lowercase MIME name. An empty name reads the available representations.
 * @return Owned data or an error such as operation_not_supported or operation_not_permitted.
 * @throws std::bad_alloc If the result cannot be allocated.
 */
[[nodiscard]] ReadResult Read(std::string_view mime = {});

/**
 * @brief Offer a new item to the system clipboard.
 * @details Concurrent or reentrant operations return device_or_resource_busy. Run on the host UI
 *          thread during a user copy action when required by the backend. Empty data clears the
 *          board, subject to the native platform. Concurrent mutation of data requires caller
 *          synchronization.
 * @param data Borrowed item. The backend owns the published bytes before this call returns.
 * @return Success or an error reported by the backend.
 * @throws std::bad_alloc If a native representation cannot be prepared in memory.
 */
[[nodiscard]] std::error_code Write(const Data& data);

/**
 * @brief Read just the plain-text format.
 * @return Owned UTF-8 text, no value when absent, or a clipboard access error.
 */
[[nodiscard]] TextResult ReadText();

/**
 * @brief Replace the clipboard with a plain-text item.
 * @param text Borrowed NUL-free UTF-8 text.
 * @return Success or a clipboard access or validation error.
 */
[[nodiscard]] std::error_code WriteText(std::string_view text);

/**
 * @brief Read a clipboard item with completion on the backend's execution thread.
 * @details The callback can run inline or on the destination thread. Posting to a UI loop does
 *          not wait for completion. Native requests run in submission order. A dispatcher that
 *          discards posted work completes it with operation_canceled on the discarding thread.
 *          Do not wait for another request from a completion or UI event loop. Submit browser
 *          requests from the user gesture handler. Overlapping browser requests report
 *          device_or_resource_busy. Completion must not throw.
 * @param complete Required callback receiving the owned result or scheduling error.
 * @param mime Optional lowercase format name, owned by the request.
 * @throws std::bad_alloc If the completion cannot be allocated.
 */
void ReadAsync(ReadCallback complete, std::string mime = {});

/**
 * @brief Write a clipboard item with completion on the backend's execution thread.
 * @details Uses the same queue and scheduling rules as ReadAsync(). The call may complete inline.
 *          Pass an rvalue to transfer a large item by move.
 * @param data Item owned by the request until publication finishes.
 * @param complete Required callback receiving success or an access or scheduling error.
 * @throws std::bad_alloc If the completion cannot be allocated.
 */
void WriteAsync(Data data, WriteCallback complete);

/**
 * @brief Read plain text using the same scheduling rules as ReadAsync().
 * @param complete Required callback receiving owned UTF-8 text, an absent value, or an error.
 * @throws std::bad_alloc If the completion cannot be allocated.
 */
void ReadTextAsync(TextCallback complete);

/**
 * @brief Publish plain text using the same scheduling rules as WriteAsync().
 * @param text Borrowed UTF-8 text, copied before returning.
 * @param complete Required callback receiving success or an error.
 * @throws std::bad_alloc If the text or completion cannot be allocated.
 */
void WriteTextAsync(std::string_view text, WriteCallback complete);

}  // namespace XOS::Clipboard

#endif  // XOS_CLIPBOARD_CLIPBOARD_H
