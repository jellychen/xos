/**
 * @file native-directory-unsupported.cc
 * @brief Keeps directory enumeration callable when the target has no native directory backend.
 */

#include "native-directory.h"
#include "posix-support.h"

#if !defined(_WIN32) && !defined(COMMON_HAS_POSIX_DIRECTORY)

namespace XOS::Common::Detail {

/**
 * @brief Empty type required to define the common cursor destructor on this target.
 */
struct NativeDirectory::Cursor {};

/**
 * @brief Define the move constructor for a cursor that cannot be opened on this target.
 * @param other Unsupported cursor.
 */
NativeDirectory::NativeDirectory(NativeDirectory&& other) noexcept = default;

/**
 * @brief Define the common destructor on the unsupported target.
 */
NativeDirectory::~NativeDirectory() = default;

/**
 * @brief Report the absence of a directory backend.
 * @param path Validated path supplied by the caller.
 * @return operation_not_supported.
 */
Result<NativeDirectory, std::error_code> NativeDirectory::OpenRoot(
    const std::filesystem::path& path) {
    static_cast<void>(path);
    return Result<NativeDirectory, std::error_code>::Failure(
        std::make_error_code(std::errc::operation_not_supported));
}

/**
 * @brief Reject opening a child without a native backend.
 * @return operation_not_supported.
 */
Result<NativeDirectory, std::error_code> NativeDirectory::OpenChild() const {
    return Result<NativeDirectory, std::error_code>::Failure(
        std::make_error_code(std::errc::operation_not_supported));
}

/**
 * @brief Reject advancing a cursor without a native backend.
 * @return operation_not_supported.
 */
Result<bool, std::error_code> NativeDirectory::Advance() noexcept {
    return Result<bool, std::error_code>::Failure(
        std::make_error_code(std::errc::operation_not_supported));
}

/**
 * @brief Return no name when a native cursor cannot be opened.
 * @return Empty view.
 */
NativeDirectory::NameView NativeDirectory::CurrentName() const noexcept {
    return {};
}

/**
 * @brief Reject metadata queries without a directory backend.
 * @return operation_not_supported.
 */
Result<FileEntry, std::error_code> NativeDirectory::ReadInfo() const noexcept {
    return Result<FileEntry, std::error_code>::Failure(
        std::make_error_code(std::errc::operation_not_supported));
}

/**
 * @brief Report no match when a native cursor cannot be opened.
 * @param pattern Filename pattern supplied to enumeration.
 * @return False.
 */
bool NativeDirectory::Matches(const std::filesystem::path::string_type& pattern) const {
    static_cast<void>(pattern);
    return false;
}

}  // namespace XOS::Common::Detail

#endif
