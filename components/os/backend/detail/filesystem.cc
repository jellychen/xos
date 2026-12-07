/**
 * @file filesystem.cc
 * @brief Implements native directory and link operations.
 */

#include "../../filesystem.h"
#include "native-path.h"

#ifdef _WIN32
#include <windows.h>
#elif defined(NXR_OS_HAS_POSIX)
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace XOS::OS {

namespace {

using Detail::WithPath;

using Detail::WithPaths;

/**
 * @brief Convert a filesystem status into a typed result.
 * @param error Error from a filesystem operation, possibly empty.
 * @return Success or the reported error.
 */
[[maybe_unused]] Result<void> FromError(const std::error_code& error) {
    return error ? Result<void>::Failure(error) : Result<void>::Success();
}

/**
 * @brief Move a path with the requested disposition of an existing destination.
 * @param source Existing path.
 * @param destination New path.
 * @param replace Whether an existing file may be replaced on Windows.
 * @return Success or an error.
 */
Result<void>
MovePath(XOS::Common::Path::PathView source, XOS::Common::Path::PathView destination, bool replace) {
#ifdef NXR_OS_HAS_NATIVE
    return WithPaths(source, destination, [replace](const auto& from, const auto& to) {
#ifdef _WIN32
        return MoveFileExW(from.c_str(), to.c_str(), replace ? MOVEFILE_REPLACE_EXISTING : 0)
                   ? Result<void>::Success()
                   : Result<void>::Failure(XOS::Common::Path::Detail::WinError(GetLastError()));
#else
        static_cast<void>(replace);
        std::error_code error;
        std::filesystem::rename(from, to, error);
        return FromError(error);
#endif
    });
#else
    static_cast<void>(source);
    static_cast<void>(destination);
    static_cast<void>(replace);
    return Detail::Unsupported<void>();
#endif
}

}  // namespace

/**
 * @brief Read the current working directory (Python os.getcwd).
 * @return Owned path or an error.
 */
Result<std::string> GetCwd() {
#ifdef NXR_OS_HAS_NATIVE
    try {
        std::error_code error;
        const auto      path = std::filesystem::current_path(error);
        if (error) {
            return Result<std::string>::Failure(error);
        }
        return Result<std::string>::Success(XOS::Common::Path::Detail::EncodeNative(path));
    } catch (const std::system_error& error) {
        return Result<std::string>::Failure(error.code());
    }
#else
    return Detail::Unsupported<std::string>();
#endif
}

/**
 * @brief Set the process working directory (Python os.chdir).
 * @param path Path in UTF-8 on Windows or native bytes on POSIX.
 * @return Success or an error.
 */
Result<void> Chdir(XOS::Common::Path::PathView path) {
#ifdef NXR_OS_HAS_NATIVE
    return WithPath<void>(path, [](const auto& native) {
        std::error_code error;
        std::filesystem::current_path(native, error);
        return FromError(error);
    });
#else
    static_cast<void>(path);
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Create one directory (Python os.mkdir).
 * @param path Path in UTF-8 on Windows or native bytes on POSIX.
 * @param mode POSIX permission bits before umask. Windows uses the inherited ACL.
 * @return Success or an error.
 */
Result<void> MkDir(XOS::Common::Path::PathView path, unsigned mode) {
    return WithPath<void>(path, [mode](const auto& native) {
#ifdef _WIN32
        static_cast<void>(mode);
        return CreateDirectoryW(native.c_str(), nullptr)
                   ? Result<void>::Success()
                   : Result<void>::Failure(XOS::Common::Path::Detail::WinError(GetLastError()));
#elif defined(NXR_OS_HAS_POSIX)
        return Detail::CheckStatus(::mkdir(native.c_str(), static_cast<mode_t>(mode)));
#else
        static_cast<void>(native);
        static_cast<void>(mode);
        return Detail::Unsupported<void>();
#endif
    });
}

/**
 * @brief Remove an empty directory (Python os.rmdir).
 * @param path Path in UTF-8 on Windows or native bytes on POSIX.
 * @return Success or an error.
 */
Result<void> RmDir(XOS::Common::Path::PathView path) {
    return WithPath<void>(path, [](const auto& native) {
#if defined(NXR_OS_HAS_NATIVE)
#ifdef _WIN32
        return RemoveDirectoryW(native.c_str())
                   ? Result<void>::Success()
                   : Result<void>::Failure(XOS::Common::Path::Detail::WinError(GetLastError()));
#else
        return Detail::CheckStatus(::rmdir(native.c_str()));
#endif
#else
        static_cast<void>(native);
        return Detail::Unsupported<void>();
#endif
    });
}

/**
 * @brief Remove a file or symbolic link (Python os.unlink and os.remove).
 * @param path Path in UTF-8 on Windows or native bytes on POSIX.
 * @return Success or an error.
 */
Result<void> Unlink(XOS::Common::Path::PathView path) {
    return WithPath<void>(path, [](const auto& native) {
#if defined(NXR_OS_HAS_NATIVE)
#ifdef _WIN32
        // Windows directory reparse points use RemoveDirectory, which removes the link itself.
        const DWORD attributes    = GetFileAttributesW(native.c_str());
        const bool  directoryLink = attributes != INVALID_FILE_ATTRIBUTES &&
                                   (attributes & FILE_ATTRIBUTE_DIRECTORY) &&
                                   (attributes & FILE_ATTRIBUTE_REPARSE_POINT);
        const BOOL removed =
            directoryLink ? RemoveDirectoryW(native.c_str()) : DeleteFileW(native.c_str());
        return removed ? Result<void>::Success()
                       : Result<void>::Failure(XOS::Common::Path::Detail::WinError(GetLastError()));
#else
        return Detail::CheckStatus(::unlink(native.c_str()));
#endif
#else
        static_cast<void>(native);
        return Detail::Unsupported<void>();
#endif
    });
}

/**
 * @brief Rename a path (Python os.rename).
 * @param source Source path, or the text of a symbolic link target.
 * @param destination Destination path.
 * @return Success or an error. Windows fails if the destination already exists.
 */
Result<void> Rename(XOS::Common::Path::PathView source, XOS::Common::Path::PathView destination) {
    return MovePath(source, destination, false);
}

/**
 * @brief Rename and replace an existing destination file (Python os.replace).
 * @param source Source path, or the text of a symbolic link target.
 * @param destination Destination path.
 * @return Success or an error.
 */
Result<void> Replace(XOS::Common::Path::PathView source, XOS::Common::Path::PathView destination) {
    return MovePath(source, destination, true);
}

/**
 * @brief Create a hard link (Python os.link).
 * @param source Source path, or the text of a symbolic link target.
 * @param destination Destination path.
 * @return Success or an error.
 */
Result<void> Link(XOS::Common::Path::PathView source, XOS::Common::Path::PathView destination) {
#ifdef NXR_OS_HAS_NATIVE
    return WithPaths(source, destination, [](const auto& existing, const auto& created) {
        std::error_code error;
        std::filesystem::create_hard_link(existing, created, error);
        return FromError(error);
    });
#else
    static_cast<void>(source);
    static_cast<void>(destination);
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Create a symbolic link (Python os.symlink).
 * @param source Source path, or the text of a symbolic link target.
 * @param destination Destination path.
 * @param targetIsDirectory Windows link type, required for a missing directory target.
 * @return Success or an error.
 */
Result<void>
Symlink(XOS::Common::Path::PathView source, XOS::Common::Path::PathView destination, bool targetIsDirectory) {
#ifdef NXR_OS_HAS_NATIVE
    return WithPaths(
        source, destination, [targetIsDirectory](const auto& target, const auto& link) {
            std::error_code error;
#ifdef _WIN32
            // A directory target can be inferred when the destination-relative target exists.
            std::error_code probeError;
            if (targetIsDirectory ||
                std::filesystem::is_directory(link.parent_path() / target, probeError)) {
                std::filesystem::create_directory_symlink(target, link, error);
            } else {
                std::filesystem::create_symlink(target, link, error);
            }
#else
        static_cast<void>(targetIsDirectory);
        std::filesystem::create_symlink(target, link, error);
#endif
            return FromError(error);
        });
#else
    static_cast<void>(source);
    static_cast<void>(destination);
    static_cast<void>(targetIsDirectory);
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Read the stored target of a symbolic link (Python os.readlink).
 * @param path Path in UTF-8 on Windows or native bytes on POSIX.
 * @return Owned target spelling or an error.
 */
Result<std::string> ReadLink(XOS::Common::Path::PathView path) {
#ifdef NXR_OS_HAS_NATIVE
    using Return = Result<std::string>;
    return WithPath<std::string>(path, [](const auto& native) -> Return {
        std::error_code error;
        const auto      target = std::filesystem::read_symlink(native, error);
        return error ? Return::Failure(error)
                     : Return::Success(XOS::Common::Path::Detail::EncodeNative(target));
    });
#else
    static_cast<void>(path);
    return Detail::Unsupported<std::string>();
#endif
}

}  // namespace XOS::OS
