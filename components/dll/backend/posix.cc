/**
 * @file posix.cc
 * @brief Resolves and manages POSIX dynamic-loader references.
 */

#include "platform.h"

#ifdef XOS_DLL_DARWIN_IMAGE
#include "darwin-image.h"
#endif

#include <dlfcn.h>

namespace XOS::Dll::Detail {

/**
 * @brief Load and eagerly bind imports while keeping exports local to the handle.
 * @param path Library path, made absolute before opening.
 * @return Owned handle or the dynamic loader's diagnostic.
 */
Result<void*> Open(std::filesystem::path& path) {
    if (const auto status = NormalizePath(path); !status) {
        return Result<void*>::Failure(status.GetError());
    }

    // Darwin's RTLD_FIRST excludes unrelated dependency symbols from handle lookup.
#ifdef XOS_DLL_DARWIN_IMAGE
    auto image = std::make_unique<DarwinImage>();
    image->CaptureFile(path);
    image->handle_ = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL | RTLD_FIRST);
    if (image->handle_) {
        image->ConfirmFile(path);
        return Result<void*>::Success(image.release());
    }
#else
    int flags = RTLD_NOW;
#ifdef RTLD_LOCAL
    flags |= RTLD_LOCAL;
#endif
    if (auto* handle = dlopen(path.c_str(), flags)) {
        return Result<void*>::Success(handle);
    }
#endif
    const char* error = dlerror();
    return Result<void*>::Failure(error ? error : "dlopen failed");
}

/**
 * @brief Drop the native loader reference.
 * @param handle Owned non-null loader handle.
 */
void Close(void* handle) noexcept {
#ifdef XOS_DLL_DARWIN_IMAGE
    delete static_cast<DarwinImage*>(handle);
#else
    dlclose(handle);
#endif
}

/**
 * @brief Resolve a native name, using ELF version lookup when requested.
 * @param handle Borrowed loader handle, or null for an empty library.
 * @param symbol Export identity to validate and resolve.
 * @return Borrowed pointer, including a successful null value, or a diagnostic.
 */
Result<void*> Find(void* handle, const SymbolQuery& symbol) {
    if (const auto status = ValidateLookup(handle, symbol); !status) {
        return Result<void*>::Failure(status.GetError());
    }
    if (symbol.ordinal_) {
        return Result<void*>::Failure(
            Error{ErrorCode::UNSUPPORTED, "Ordinal lookup requires a PE image"});
    }

#ifdef XOS_DLL_DARWIN_IMAGE
    if (!symbol.version_.empty()) {
        return Result<void*>::Failure(
            Error{ErrorCode::UNSUPPORTED, "Mach-O exports do not have ELF symbol versions"});
    }
    handle = static_cast<const DarwinImage*>(handle)->handle_;
#endif

    // A null pointer by itself is not a lookup error on ELF.
    dlerror();
    void* address = nullptr;
    if (symbol.version_.empty()) {
        address = dlsym(handle, symbol.name_.data());
    } else {
#ifdef __GLIBC__
        address = dlvsym(handle, symbol.name_.data(), symbol.version_.data());
#else
        // A non-default version cannot be accurately resolved by name alone.
        if (!symbol.is_default_version_) {
            return Result<void*>::Failure(Error{
                ErrorCode::UNSUPPORTED, "The native loader does not support versioned lookup"});
        }
        address = dlsym(handle, symbol.name_.data());
#endif
    }
    if (const char* error = dlerror()) {
        return Result<void*>::Failure(error);
    }
    return Result<void*>::Success(address);
}

}  // namespace XOS::Dll::Detail
