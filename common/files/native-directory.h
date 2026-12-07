/**
 * @file native-directory.h
 * @brief Internal cursor for native directory handles and names.
 */

#ifndef COMMON_FILES_NATIVE_DIRECTORY_H
#define COMMON_FILES_NATIVE_DIRECTORY_H

#include "entry.h"
#include "../types/result.h"

#include <memory>
#include <string_view>
#include <system_error>

namespace XOS::Common::Detail {

/**
 * @brief Owns an open directory and one native enumeration cursor.
 */
class NativeDirectory final {
public:

    /**
     * @brief Borrowed filename in the platform's native encoding.
     */
    using NameView = std::basic_string_view<std::filesystem::path::value_type>;

    /**
     * @brief Open the requested starting directory.
     * @param path Valid filesystem path. The operation follows a root link.
     * @return Directory cursor or the OS error.
     */
    [[nodiscard]] static Result<NativeDirectory, std::error_code> OpenRoot(
        const std::filesystem::path& path);

    /**
     * @brief Open the current ordinary directory entry relative to this handle.
     * @return Directory cursor or the OS error. Link traversal is forbidden.
     */
    [[nodiscard]] Result<NativeDirectory, std::error_code> OpenChild() const;

    /**
     * @brief Read the next native entry, which replaces the previous current entry.
     * @return True for an entry, false at EOF, or a native read error.
     */
    [[nodiscard]] Result<bool, std::error_code> Advance() noexcept;

    /**
     * @brief Borrow the filename of the last successful Advance() call.
     * @return Name view valid until the next advance or closure of the directory.
     */
    [[nodiscard]] NameView CurrentName() const noexcept;

    /**
     * @brief Read metadata for the current directory entry without resolving a link.
     * @return Snapshot with an empty display path, or a native metadata error.
     */
    [[nodiscard]] Result<FileEntry, std::error_code> ReadInfo() const noexcept;

    /**
     * @brief Compare the current filename with a validated native glob.
     * @param pattern Null-terminated filename pattern.
     * @return True when the name matches.
     */
    [[nodiscard]] bool Matches(const std::filesystem::path::string_type& pattern) const;

    /**
     * @brief Transfer the directory cursor.
     * @param other Cursor to consume.
     */
    NativeDirectory(NativeDirectory&& other) noexcept;

    /**
     * @brief Close the owned native directory.
     */
    ~NativeDirectory();

private:

    struct Cursor;

    /**
     * @brief Adopt a native cursor whose resources are already assigned.
     * @param cursor Owned native state.
     */
    explicit NativeDirectory(std::unique_ptr<Cursor> cursor) noexcept;

    /**
     * @brief Adopt a native handle and allocate cursor storage.
     * @param handle Open native directory handle, transferred even if allocation fails.
     * @return Owned directory cursor.
     */
    [[nodiscard]] static Result<NativeDirectory, std::error_code> Adopt(void* handle);

    /**
     * @brief Owned platform cursor state.
     */
    std::unique_ptr<Cursor> cursor_;
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_FILES_NATIVE_DIRECTORY_H
