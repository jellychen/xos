/**
 * @file directory-descriptor.cc
 * @brief Implements directory-relative operations using POSIX *at calls.
 */

#include "../../directory-descriptor.h"
#include "native-path.h"
#include "retry.h"

#ifdef NXR_OS_HAS_POSIX
#include <cstdio>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace XOS::OS {

/**
 * @brief Open a non-inheritable descriptor using a directory-relative path.
 * @param directory Borrowed directory descriptor.
 * @param path Borrowed file or directory path.
 * @param flags Native open flags.
 * @param mode File creation permissions.
 * @return Owned descriptor or an error.
 */
Result<int> OpenAt(
    [[maybe_unused]] int                    directory,
    [[maybe_unused]] XOS::Common::Path::PathView path,
    [[maybe_unused]] int                    flags,
    [[maybe_unused]] unsigned               mode) {
#if defined(NXR_OS_HAS_POSIX) && defined(AT_FDCWD) && defined(O_CLOEXEC)
    return Detail::WithPath<int>(path, [&](const auto& native) {
        const auto fd = Detail::RetryInterrupted([&] {
            return ::openat(
                directory, native.c_str(), flags | O_CLOEXEC, static_cast<mode_t>(mode));
        });
        return fd < 0 ? Result<int>::Failure(Detail::ErrnoError()) : Result<int>::Success(fd);
    });
#else
    return Detail::Unsupported<int>();
#endif
}

/**
 * @brief Create a directory relative to a borrowed descriptor.
 * @param directory Parent descriptor.
 * @param path Borrowed path.
 * @param mode Native creation permission bits.
 * @return Success or an error.
 */
Result<void> MkDirAt(
    [[maybe_unused]] int                    directory,
    [[maybe_unused]] XOS::Common::Path::PathView path,
    [[maybe_unused]] unsigned               mode) {
#if defined(NXR_OS_HAS_POSIX) && defined(AT_FDCWD)
    return Detail::WithPath<void>(path, [&](const auto& native) {
        return Detail::CheckStatus(::mkdirat(directory, native.c_str(), static_cast<mode_t>(mode)));
    });
#else
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Unlink an entry relative to a borrowed directory descriptor.
 * @param directory Borrowed directory descriptor.
 * @param path Borrowed entry path.
 * @return Success or an error.
 */
Result<void> UnlinkAt(
    [[maybe_unused]] int                    directory,
    [[maybe_unused]] XOS::Common::Path::PathView path) {
#if defined(NXR_OS_HAS_POSIX) && defined(AT_FDCWD)
    return Detail::WithPath<void>(path, [&](const auto& native) {
        return Detail::CheckStatus(::unlinkat(directory, native.c_str(), 0));
    });
#else
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Remove an empty directory relative to a borrowed directory descriptor.
 * @param directory Borrowed parent directory descriptor.
 * @param path Borrowed entry path.
 * @return Success or an error.
 */
Result<void> RmDirAt([[maybe_unused]] int directory, [[maybe_unused]] XOS::Common::Path::PathView path) {
#if defined(NXR_OS_HAS_POSIX) && defined(AT_REMOVEDIR)
    return Detail::WithPath<void>(path, [&](const auto& native) {
        return Detail::CheckStatus(::unlinkat(directory, native.c_str(), AT_REMOVEDIR));
    });
#else
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Rename a directory-relative entry, optionally across parent descriptors.
 * @param sourceDirectory Borrowed source descriptor.
 * @param source Borrowed source path.
 * @param destinationDirectory Borrowed destination descriptor.
 * @param destination Borrowed destination path.
 * @return Success or an error.
 */
Result<void> RenameAt(
    [[maybe_unused]] int                    sourceDirectory,
    [[maybe_unused]] XOS::Common::Path::PathView source,
    [[maybe_unused]] int                    destinationDirectory,
    [[maybe_unused]] XOS::Common::Path::PathView destination) {
#if defined(NXR_OS_HAS_POSIX) && defined(AT_FDCWD)
    return Detail::WithPaths(source, destination, [&](const auto& from, const auto& to) {
        return Detail::CheckStatus(
            ::renameat(sourceDirectory, from.c_str(), destinationDirectory, to.c_str()));
    });
#else
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Create a hard link using two directory-relative paths.
 * @param sourceDirectory Borrowed source descriptor.
 * @param source Borrowed source path.
 * @param destinationDirectory Borrowed destination descriptor.
 * @param destination Borrowed destination path.
 * @param followSymlinks Whether to resolve the source's final link.
 * @return Success or an error.
 */
Result<void> LinkAt(
    [[maybe_unused]] int                    sourceDirectory,
    [[maybe_unused]] XOS::Common::Path::PathView source,
    [[maybe_unused]] int                    destinationDirectory,
    [[maybe_unused]] XOS::Common::Path::PathView destination,
    [[maybe_unused]] bool                   followSymlinks) {
#if defined(NXR_OS_HAS_POSIX) && defined(AT_SYMLINK_FOLLOW)
    return Detail::WithPaths(source, destination, [&](const auto& from, const auto& to) {
        return Detail::CheckStatus(::linkat(
            sourceDirectory,
            from.c_str(),
            destinationDirectory,
            to.c_str(),
            followSymlinks ? AT_SYMLINK_FOLLOW : 0));
    });
#else
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Use a descriptor as the base directory for a new symbolic link.
 * @param directory Borrowed parent descriptor.
 * @param target Link target spelling.
 * @param path Link path relative to the descriptor.
 * @return Success or an error.
 */
Result<void> SymlinkAt(
    [[maybe_unused]] int                    directory,
    [[maybe_unused]] XOS::Common::Path::PathView target,
    [[maybe_unused]] XOS::Common::Path::PathView path) {
#if defined(NXR_OS_HAS_POSIX) && defined(AT_FDCWD)
    return Detail::WithPaths(target, path, [&](const auto& linkTarget, const auto& link) {
        return Detail::CheckStatus(::symlinkat(linkTarget.c_str(), directory, link.c_str()));
    });
#else
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Read the entire target of a directory-relative symbolic link.
 * @param directory Borrowed directory descriptor.
 * @param path Borrowed symbolic link path.
 * @return Owned target or an error.
 */
Result<std::string> ReadLinkAt(
    [[maybe_unused]] int                    directory,
    [[maybe_unused]] XOS::Common::Path::PathView path) {
#if defined(NXR_OS_HAS_POSIX) && defined(AT_FDCWD)
    using Return = Result<std::string>;
    return Detail::WithPath<std::string>(path, [&](const auto& native) {
        std::string target(256, '\0');
        for (;;) {
            const auto count =
                ::readlinkat(directory, native.c_str(), target.data(), target.size());
            if (count < 0) {
                return Return::Failure(Detail::ErrnoError());
            }
            if (static_cast<std::size_t>(count) < target.size()) {
                target.resize(static_cast<std::size_t>(count));
                return Return::Success(std::move(target));
            }
            // A full buffer may indicate truncation. Retry with room for the whole target.
            if (target.size() > target.max_size() / 2) {
                return Return::Failure(std::make_error_code(std::errc::value_too_large));
            }
            target.resize(target.size() * 2);
        }
    });
#else
    return Detail::Unsupported<std::string>();
#endif
}

/**
 * @brief Ask the implementation to check access with the supplied directory and credentials.
 * @param directory Borrowed directory descriptor.
 * @param path Borrowed path.
 * @param mode Native access mask.
 * @param effectiveIds Whether to use effective credentials.
 * @param followSymlinks Whether to check the final link's target.
 * @return Access decision or an error for an unavailable argument combination.
 */
Result<bool> AccessAt(
    [[maybe_unused]] int                    directory,
    [[maybe_unused]] XOS::Common::Path::PathView path,
    [[maybe_unused]] int                    mode,
    [[maybe_unused]] bool                   effectiveIds,
    [[maybe_unused]] bool                   followSymlinks) {
#if defined(NXR_OS_HAS_POSIX) && defined(AT_FDCWD)
    if (mode < 0 || (mode & ~(R_OK | W_OK | X_OK)) != 0) {
        return Result<bool>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    int flags = 0;
    if (effectiveIds) {
#ifdef AT_EACCESS
        flags |= AT_EACCESS;
#else
        return Detail::Unsupported<bool>();
#endif
    }
    if (!followSymlinks) {
#ifdef AT_SYMLINK_NOFOLLOW
        flags |= AT_SYMLINK_NOFOLLOW;
#else
        return Detail::Unsupported<bool>();
#endif
    }
    return Detail::WithPath<bool>(path, [&](const auto& native) {
        if (::faccessat(directory, native.c_str(), mode, flags) == 0) {
            return Result<bool>::Success(true);
        }
        const auto error = Detail::ErrnoError();
        return IsUnsupported(error) ? Result<bool>::Failure(error) : Result<bool>::Success(false);
    });
#else
    return Detail::Unsupported<bool>();
#endif
}

}  // namespace XOS::OS
