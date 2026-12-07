/**
 * @file enumerator.h
 * @brief Streams a directory tree through native directory handles.
 */

#ifndef COMMON_FILES_ENUMERATOR_H
#define COMMON_FILES_ENUMERATOR_H

#include "enumeration-options.h"
#include "../types/result.h"

#include <memory>
#include <system_error>

namespace XOS::Common {

/**
 * @brief Move-only cursor for blocking directory enumeration on one thread at a time.
 * @details Open() follows the caller-supplied root path. Descending uses the open parent handle
 *          and rejects links. Returned paths describe the observed entries and can become stale
 *          when the tree changes. Order is unspecified and enumeration is not a snapshot.
 */
class FileEnumerator final {
public:

    /**
     * @brief Open a root directory and retain its native handle.
     * @param root Native filesystem path, relative or absolute.
     * @param options Entry filters, traversal limits and error handling policy.
     * @return Owned cursor, invalid_argument for invalid inputs, operation_not_supported for
     *         an unavailable backend, or the native error.
     * @throws std::bad_alloc If options, path or cursor storage cannot be allocated.
     */
    [[nodiscard]] static Result<FileEnumerator, std::error_code> Open(
        const std::filesystem::path&  root,
        const FileEnumerationOptions& options = {});

    /**
     * @brief Transfer the cursor and its open directory handles.
     * @param other Cursor to consume. Its subsequent Next() calls report end of enumeration.
     */
    FileEnumerator(FileEnumerator&& other) noexcept;

    /**
     * @brief Replace the current cursor and release its former handles.
     * @param other Cursor to consume.
     * @return This cursor.
     */
    FileEnumerator& operator=(FileEnumerator&& other) noexcept;

    /**
     * @brief Release all remaining directory handles.
     */
    ~FileEnumerator();

    /**
     * @brief Advance to the next selected entry, opening child directories only as needed.
     * @return Owned entry, an empty optional at end of enumeration, or a sticky terminal error.
     * @throws std::bad_alloc If a path or traversal storage cannot be allocated.
     */
    [[nodiscard]] Result<std::optional<FileEntry>, std::error_code> Next();

private:

    struct State;

    /**
     * @brief Adopt an initialized enumeration state.
     * @param state Owned cursor state.
     */
    explicit FileEnumerator(std::unique_ptr<State> state) noexcept;

    /**
     * @brief Traversal state with the open native handles and copy of the options.
     */
    std::unique_ptr<State> state_;
};

}  // namespace XOS::Common

#endif  // COMMON_FILES_ENUMERATOR_H
