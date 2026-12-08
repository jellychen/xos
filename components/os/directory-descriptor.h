/**
 * @file directory-descriptor.h
 * @brief Provides native operations relative to open directory descriptors.
 */

#ifndef NXR_OS_DIRECTORY_DESCRIPTOR_H
#define NXR_OS_DIRECTORY_DESCRIPTOR_H

#include "file-status.h"
#include "result.h"

#include "common/path/path.h"

#include <string>

namespace XOS::OS {

/**
 * @brief Open a file relative to a directory (Python os.open with dir_fd).
 * @param directory Borrowed directory descriptor. Absolute paths ignore it.
 * @param path Borrowed path.
 * @param flags Native open flags.
 * @param mode Permission bits for a newly created file.
 * @return Non-inheritable caller-owned descriptor or an error.
 */
[[nodiscard]] Result<int>
OpenAt(int directory, XOS::Common::Path::PathView path, int flags, unsigned mode = 0666);

/**
 * @brief Query status relative to a directory (Python os.stat with dir_fd).
 * @param directory Borrowed directory descriptor.
 * @param path Borrowed path.
 * @param followSymlinks Whether to resolve the final link.
 * @return File status or an error.
 */
[[nodiscard]] Result<FileStatus>
StatAt(int directory, XOS::Common::Path::PathView path, bool followSymlinks = true);

/**
 * @brief Create a directory relative to a descriptor (Python os.mkdir with dir_fd).
 * @param directory Borrowed parent directory descriptor.
 * @param path Borrowed path.
 * @param mode Permission bits before applying the umask.
 * @return Success or an error.
 */
[[nodiscard]] Result<void>
MkDirAt(int directory, XOS::Common::Path::PathView path, unsigned mode = 0777);

/**
 * @brief Remove a non-directory entry relative to a descriptor (Python os.unlink with dir_fd).
 * @param directory Borrowed directory descriptor.
 * @param path Borrowed path.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> UnlinkAt(int directory, XOS::Common::Path::PathView path);

/**
 * @brief Remove an empty directory relative to a descriptor (Python os.rmdir with dir_fd).
 * @param directory Borrowed parent directory descriptor.
 * @param path Borrowed path.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> RmDirAt(int directory, XOS::Common::Path::PathView path);

/**
 * @brief Rename relative to source and destination descriptors (Python os.rename with dir_fd).
 * @param sourceDirectory Borrowed source parent directory descriptor.
 * @param source Borrowed source path.
 * @param destinationDirectory Borrowed destination parent directory descriptor.
 * @param destination Borrowed destination path.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> RenameAt(
    int                    sourceDirectory,
    XOS::Common::Path::PathView source,
    int                    destinationDirectory,
    XOS::Common::Path::PathView destination);

/**
 * @brief Rename with replacement relative to descriptors (Python os.replace with dir_fd).
 * @param sourceDirectory Borrowed source parent directory descriptor.
 * @param source Borrowed source path.
 * @param destinationDirectory Borrowed destination parent directory descriptor.
 * @param destination Borrowed destination path.
 * @return Success or an error.
 */
[[nodiscard]] inline Result<void> ReplaceAt(
    int                    sourceDirectory,
    XOS::Common::Path::PathView source,
    int                    destinationDirectory,
    XOS::Common::Path::PathView destination) {
    return RenameAt(sourceDirectory, source, destinationDirectory, destination);
}

/**
 * @brief Create a hard link relative to descriptors (Python os.link with dir_fd).
 * @param sourceDirectory Borrowed source parent directory descriptor.
 * @param source Borrowed source path.
 * @param destinationDirectory Borrowed destination parent directory descriptor.
 * @param destination Borrowed destination path.
 * @param followSymlinks Whether to link the source target when the source is a symbolic link.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> LinkAt(
    int                    sourceDirectory,
    XOS::Common::Path::PathView source,
    int                    destinationDirectory,
    XOS::Common::Path::PathView destination,
    bool                   followSymlinks = true);

/**
 * @brief Create a symbolic link relative to a descriptor (Python os.symlink with dir_fd).
 * @param directory Borrowed parent directory descriptor where the link is created.
 * @param target Borrowed target spelling stored in the link.
 * @param path Borrowed path for the link.
 * @return Success or an error.
 */
[[nodiscard]] Result<void>
SymlinkAt(int directory, XOS::Common::Path::PathView target, XOS::Common::Path::PathView path);

/**
 * @brief Read a symbolic link relative to a descriptor (Python os.readlink with dir_fd).
 * @param directory Borrowed directory descriptor.
 * @param path Borrowed path of the symbolic link.
 * @return Owned target spelling or an error.
 */
[[nodiscard]] Result<std::string> ReadLinkAt(int directory, XOS::Common::Path::PathView path);

/**
 * @brief Check access relative to a descriptor (Python os.access with dir_fd).
 * @param directory Borrowed directory descriptor.
 * @param path Borrowed path.
 * @param mode Native access mask.
 * @param effectiveIds Whether to check against effective credentials.
 * @param followSymlinks Whether to check the final link's target.
 * @return Access decision or an error for an unavailable option.
 */
[[nodiscard]] Result<bool> AccessAt(
    int                    directory,
    XOS::Common::Path::PathView path,
    int                    mode,
    bool                   effectiveIds   = false,
    bool                   followSymlinks = true);

}  // namespace XOS::OS

#endif  // NXR_OS_DIRECTORY_DESCRIPTOR_H
