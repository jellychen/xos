/**
 * @file filesystem.h
 * @brief Provides native directory and link operations from Python os.
 */

#ifndef NXR_OS_FILESYSTEM_H
#define NXR_OS_FILESYSTEM_H

#include "directory-scan.h"
#include "result.h"

#include "common/path/path.h"

#include <filesystem>
#include <string>
#include <vector>

namespace XOS::OS {

/**
 * @brief Read the current working directory (Python os.getcwd).
 * @return Owned path or an error.
 */
[[nodiscard]] Result<std::string> GetCwd();

/**
 * @brief Set the process working directory (Python os.chdir).
 * @param path Path in UTF-8 on Windows or native bytes on POSIX.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> Chdir(XOS::Common::Path::PathView path);

/**
 * @brief Open a lazy directory scan (Python os.scandir).
 * @param path Directory to enumerate. Defaults to the current working directory.
 * @return Owned scan or an error.
 */
[[nodiscard]] Result<DirectoryScan> ScanDir(XOS::Common::Path::PathView path = ".");

/**
 * @brief List the names in a directory (Python os.listdir).
 * @param path Directory to enumerate. Defaults to the current working directory.
 * @return Owned names in enumeration order or an error.
 */
[[nodiscard]] Result<std::vector<std::string>> ListDir(XOS::Common::Path::PathView path = ".");

/**
 * @brief Create one directory (Python os.mkdir).
 * @param path Path in UTF-8 on Windows or native bytes on POSIX.
 * @param mode POSIX permission bits before umask. Windows uses the inherited ACL.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> MkDir(XOS::Common::Path::PathView path, unsigned mode = 0777);

/**
 * @brief Remove an empty directory (Python os.rmdir).
 * @param path Path in UTF-8 on Windows or native bytes on POSIX.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> RmDir(XOS::Common::Path::PathView path);

/**
 * @brief Remove a file or symbolic link (Python os.unlink and os.remove).
 * @param path Path in UTF-8 on Windows or native bytes on POSIX.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> Unlink(XOS::Common::Path::PathView path);

/**
 * @brief Rename a path (Python os.rename).
 * @param source Source path, or the text of a symbolic link target.
 * @param destination Destination path.
 * @return Success or an error. Windows fails if the destination already exists.
 */
[[nodiscard]] Result<void> Rename(
    XOS::Common::Path::PathView source,
    XOS::Common::Path::PathView destination);

/**
 * @brief Rename and replace an existing destination file (Python os.replace).
 * @param source Source path, or the text of a symbolic link target.
 * @param destination Destination path.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> Replace(
    XOS::Common::Path::PathView source,
    XOS::Common::Path::PathView destination);

/**
 * @brief Create a hard link (Python os.link).
 * @param source Source path, or the text of a symbolic link target.
 * @param destination Destination path.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> Link(XOS::Common::Path::PathView source, XOS::Common::Path::PathView destination);

/**
 * @brief Create a symbolic link (Python os.symlink).
 * @param source Source path, or the text of a symbolic link target.
 * @param destination Destination path.
 * @param targetIsDirectory Windows link type, required for a missing directory target.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> Symlink(
    XOS::Common::Path::PathView source,
    XOS::Common::Path::PathView destination,
    bool                   targetIsDirectory = false);

/**
 * @brief Read the stored target of a symbolic link (Python os.readlink).
 * @param path Path in UTF-8 on Windows or native bytes on POSIX.
 * @return Owned target spelling or an error.
 */
[[nodiscard]] Result<std::string> ReadLink(XOS::Common::Path::PathView path);

}  // namespace XOS::OS

#endif  // NXR_OS_FILESYSTEM_H
