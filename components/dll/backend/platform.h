/**
 * @file platform.h
 * @brief Declares the native loader and export reader entry points.
 */

#ifndef XOS_DLL_BACKEND_PLATFORM_H
#define XOS_DLL_BACKEND_PLATFORM_H

#include "../library.h"

#include <system_error>

namespace XOS::Dll::Detail {

/**
 * @brief Borrows a symbol identity during one loader call.
 * @details Nonempty names and versions have a trailing null byte beyond the view.
 */
struct SymbolQuery {
    /**
     * @brief Exact native symbol name, empty for an ordinal-only export.
     */
    std::string_view name_;

    /**
     * @brief Optional PE ordinal.
     */
    std::optional<std::uint32_t> ordinal_ = std::nullopt;

    /**
     * @brief ELF version, empty for an unversioned lookup.
     */
    std::string_view version_ = {};

    /**
     * @brief Whether the name alone selects the requested version.
     */
    bool is_default_version_ = true;
};

/**
 * @brief Diagnostic for an operation that requires an open library.
 */
inline constexpr auto kLibraryNotLoaded = "Library is not loaded";

#ifndef XOS_DLL_NO_NATIVE_LOADER
/**
 * @brief Validate and make a library path absolute for the native loader.
 * @param path Path to validate and update on success.
 * @return Success or a diagnostic explaining the path failure.
 */
inline Result<void> NormalizePath(std::filesystem::path& path) {
    // Native loaders consume null-terminated paths.
    if (path.empty() ||
        path.native().find(std::filesystem::path::value_type{}) != path.native().npos) {
        return Result<void>::Failure("Invalid library path");
    }
    std::error_code error;
    auto            absolute = std::filesystem::absolute(path, error);
    if (error) {
        return Result<void>::Failure(error.message());
    }
    path = std::move(absolute);
    return Result<void>::Success();
}
#endif

/**
 * @brief Acquire one native loader reference.
 * @param path Path to the library, made absolute on supported targets.
 * @return Owned native handle, or a diagnostic.
 */
Result<void*> Open(std::filesystem::path& path);

/**
 * @brief Check the handle and symbol identity before a native lookup.
 * @param handle Borrowed loader handle, or null for an empty library.
 * @param symbol Name, version or ordinal identifying the export.
 * @return Success or a diagnostic for an unloaded library or invalid identity.
 */
inline Result<void> ValidateLookup(void* handle, const SymbolQuery& symbol) {
    if (!handle) {
        return Result<void>::Failure(kLibraryNotLoaded);
    }
    if ((symbol.name_.empty() && !symbol.ordinal_) ||
        symbol.name_.find('\0') != std::string_view::npos ||
        symbol.version_.find('\0') != std::string_view::npos) {
        return Result<void>::Failure("Invalid symbol name or ordinal");
    }
    return Result<void>::Success();
}

/**
 * @brief Release one native loader reference.
 * @param handle Owned non-null handle.
 */
void Close(void* handle) noexcept;

/**
 * @brief Resolve a symbol with the platform loader.
 * @param handle Borrowed loader handle, or null for an empty library.
 * @param symbol Lookup identity with a name or ordinal.
 * @return Borrowed symbol address, or a diagnostic.
 */
Result<void*> Find(void* handle, const SymbolQuery& symbol);

/**
 * @brief Read the exports declared by a native image.
 * @param handle Borrowed loader handle, or null for an empty library.
 * @return Export records for an open image, or a diagnostic.
 */
Result<std::vector<Export>> ReadExports(void* handle);

#if defined(__APPLE__) && !defined(XOS_DLL_NO_EXPORT_ENUMERATION) && \
    !defined(XOS_DLL_NO_NATIVE_LOADER)
#define XOS_DLL_DARWIN_IMAGE
/**
 * @brief Verify that cached exports still describe the pinned backing file.
 * @param handle Borrowed non-null Darwin image.
 * @return Success or a diagnostic if the file changed.
 */
Result<void> ValidateCachedExports(void* handle);
#else
/**
 * @brief Accept a snapshot whose export metadata was read from the loaded image.
 * @param handle Borrowed non-null native image.
 * @return Success because there is no separate file backing to check.
 */
inline Result<void> ValidateCachedExports(void* /* handle */) {
    return Result<void>::Success();
}
#endif

}  // namespace XOS::Dll::Detail

#endif  // XOS_DLL_BACKEND_PLATFORM_H
