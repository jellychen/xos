/**
 * @file desktop-shortcut.mm
 * @brief Creates Finder aliases on the current user's macOS desktop.
 */

#include "../../desktop-shortcut-internal.h"
#include "../../backend-internal.h"
#include "../../../../../common/files/temporary-directory.h"

#import <Foundation/Foundation.h>

#include <stdio.h>

#include <cerrno>

namespace XOS::Platform::Internal {
namespace {

using Path = std::filesystem::path;

/**
 * @brief Chooses the running application bundle or the executable of an unbundled app.
 * @return Absolute path or an empty path if Foundation cannot identify the process.
 */
Path MainApplicationPath() {
    NSBundle* bundle = NSBundle.mainBundle;
    NSURL*    url    = bundle.bundleURL;
    if (!url.pathExtension.length ||
        [url.pathExtension caseInsensitiveCompare:@"app"] != NSOrderedSame) {
        url = bundle.executableURL;
    }
    const char* path = url.fileSystemRepresentation;
    return path ? Path(path) : Path{};
}

/**
 * @brief Maps the Foundation alias failure to the portable error classes.
 * @param failure Error returned during bookmark creation or file writing.
 * @return Portable alias operation error.
 */
Error AliasError(NSError* failure) {
    if ([failure.domain isEqualToString:NSPOSIXErrorDomain]) {
        return FileError({static_cast<int>(failure.code), std::generic_category()});
    }
    if ([failure.domain isEqualToString:NSCocoaErrorDomain]) {
        switch (failure.code) {
        case NSFileReadNoPermissionError:
        case NSFileWriteNoPermissionError:
            return {ErrorCode::PERMISSION_DENIED, "macOS denied access to the alias or its target"};
        case NSFileNoSuchFileError:
        case NSFileReadNoSuchFileError:
            return Unavailable("The alias target or desktop directory is unavailable");
        default: break;
        }
    }
    return {ErrorCode::SYSTEM_ERROR, "Foundation could not create a Finder alias"};
}

}  // namespace

/**
 * @brief Checks whether the user's desktop directory is available for Finder aliases.
 * @param backend Backend with the user's desktop directory lookup.
 * @return Current desktop availability.
 */
Availability QueryNativeDesktopShortcut(const Backend& backend) {
    const auto  result = ResolveShortcutDesktop(backend);
    const auto* error  = std::get_if<Error>(&result);
    return error ? ErrorAvailability(*error) : Availability::AVAILABLE;
}

/**
 * @brief Checks Finder alias metadata for a named desktop entry without resolving its target.
 * @param backend Backend with the user's desktop directory lookup.
 * @param name Alias name supplied at creation.
 * @return True for a Finder alias, false for an absent or ordinary entry, or a read error.
 */
Result<bool> ReadNativeDesktopShortcut(const Backend& backend, std::string_view name) {
    @autoreleasepool {
        const auto desktop = ResolveShortcutDesktop(backend);
        if (const auto* error = std::get_if<Error>(&desktop)) {
            return *error;
        }
        const auto candidate = std::get<Path>(desktop) / name;
        const auto entry     = ShortcutEntryStatus(candidate);
        if (const auto* error = std::get_if<Error>(&entry)) {
            return *error;
        }
        const auto status = std::get<std::filesystem::file_status>(entry);
        if (!std::filesystem::is_regular_file(status)) {
            return std::filesystem::is_symlink(status);
        }
        NSURL*    url     = [NSURL fileURLWithFileSystemRepresentation:candidate.c_str()
                                                    isDirectory:NO
                                                  relativeToURL:nil];
        NSNumber* isAlias = nil;
        NSError*  failure = nil;
        if (![url getResourceValue:&isAlias forKey:NSURLIsAliasFileKey error:&failure]) {
            const auto error = AliasError(failure);
            return error.code_ == ErrorCode::UNAVAILABLE ? Result<bool>(false)
                                                         : Result<bool>(error);
        }
        return static_cast<bool>(isAlias.boolValue);
    }
}

/**
 * @brief Writes bookmark data as a Finder alias and publishes it without replacement.
 * @param backend Backend with the user's desktop directory lookup.
 * @param options Validated alias name and optional target.
 * @return Created alias location or its failure.
 */
Result<DesktopShortcutResult> CreateNativeDesktopShortcut(
    const Backend&                backend,
    const DesktopShortcutOptions& options) {
    @autoreleasepool {
        const auto desktop = ResolveShortcutDesktop(backend);
        if (const auto* error = std::get_if<Error>(&desktop)) {
            return *error;
        }
        const auto target = options.target_.empty() ? MainApplicationPath() : options.target_;
        if (!target.is_absolute()) {
            return Unavailable("The current application path is unavailable");
        }
        const auto status = CheckShortcutTarget(target);
        if (const auto* error = std::get_if<Error>(&status)) {
            return *error;
        }
        const auto& directory = std::get<Path>(desktop);
        auto        staging   = XOS::Common::TemporaryDirectory::Create(directory);
        if (!staging) {
            return FileError(staging.GetError());
        }
        auto       destination = directory / options.name_;
        const auto staged      = staging.GetValue().Path() / destination.filename();
        NSURL*     alias       = [NSURL fileURLWithFileSystemRepresentation:staged.c_str()
                                                      isDirectory:NO
                                                    relativeToURL:nil];
        const bool isDirectory =
            std::filesystem::is_directory(std::get<std::filesystem::file_status>(status));
        NSURL*   source  = [NSURL fileURLWithFileSystemRepresentation:target.c_str()
                                                       isDirectory:isDirectory
                                                     relativeToURL:nil];
        NSError* failure = nil;
        NSData*  bookmark =
            [source bookmarkDataWithOptions:NSURLBookmarkCreationSuitableForBookmarkFile
                includingResourceValuesForKeys:nil
                                 relativeToURL:nil
                                         error:&failure];
        if (!bookmark || ![NSURL writeBookmarkData:bookmark toURL:alias options:0 error:&failure]) {
            return AliasError(failure);
        }
        if (renamex_np(staged.c_str(), destination.c_str(), RENAME_EXCL) != 0) {
            return DesktopShortcutFileError({errno, std::generic_category()});
        }
        return DesktopShortcutResult{DesktopShortcutState::CREATED, std::move(destination)};
    }
}

}  // namespace XOS::Platform::Internal
