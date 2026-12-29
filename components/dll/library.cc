/**
 * @file library.cc
 * @brief Manages loader references and dispatches requests to the platform backend.
 */

#include "library.h"
#include "backend/platform.h"

#include <cstring>

namespace XOS::Dll::Detail {

/**
 * @brief Owns one native load and its lazily published export metadata.
 */
struct LoadedImage {
    /**
     * @brief Take the native reference after its allocation is guarded.
     * @param native Owned loader handle.
     */
    explicit LoadedImage(std::unique_ptr<void, decltype(&Close)> native) noexcept
        : native_(std::move(native)) {
    }

    /**
     * @brief Native handle closed when the last image owner releases it.
     */
    std::unique_ptr<void, decltype(&Close)> native_;

    /**
     * @brief Immutable metadata shared through atomic operations once parsed.
     */
#if defined(__cpp_lib_atomic_shared_ptr)
    std::atomic<ExportSnapshot> exports_;
#else
    ExportSnapshot exports_;
#endif
};

}  // namespace XOS::Dll::Detail

namespace XOS::Dll {

/**
 * @brief Transfer the source instance's loader reference without reopening the library.
 * @param other Library left empty by the move.
 */
Library::Library(Library&& other) noexcept : handle_(other.ExchangeHandle({})) {
}

/**
 * @brief Transfer ownership before allowing the previous image to unload.
 * @param other Library left empty when distinct from this instance.
 * @return This library.
 */
Library& Library::operator=(Library&& other) noexcept {
    if (this != &other) {
        ExchangeHandle(other.ExchangeHandle({}));
    }
    return *this;
}

/**
 * @brief Acquire a native reference and adopt it before further allocation.
 * @param path Absolute or working-directory-relative path to a native library.
 * @return Loaded instance, unsupported capability, or a diagnostic.
 */
Result<Library> Library::Load(const std::filesystem::path& path) {
    Library library;
    auto    absolutePath = path;

    const auto native = Detail::Open(absolutePath);
    if (!native) {
        return Result<Library>::Failure(native.GetError());
    }

    // Guard the loader reference before allocating image state.
    auto owner = std::unique_ptr<void, decltype(&Detail::Close)>(native.GetValue(), Detail::Close);
    library.handle_ = std::make_shared<Detail::LoadedImage>(std::move(owner));
    return Result<Library>::Success(std::move(library));
}

/**
 * @brief Check the state of this instance's reference.
 * @return True when a native handle is owned.
 */
bool Library::IsLoaded() const noexcept {
    return static_cast<bool>(Snapshot());
}

/**
 * @brief Release this instance's reference before invoking any native finalizers.
 */
void Library::Unload() noexcept {
    ExchangeHandle({});
}

/**
 * @brief Give the caller an independent copy of the shared export metadata.
 * @return Owned export records or a diagnostic.
 */
Result<std::vector<Export>> Library::EnumerateExports() const {
    auto exports = GetExportSnapshot();
    if (!exports) {
        return Result<std::vector<Export>>::Failure(std::move(exports).GetError());
    }
    return Result<std::vector<Export>>::Success(*exports.GetValue());
}

/**
 * @brief Reuse or publish immutable export metadata for the current load.
 * @return Shared export records or the backend diagnostic.
 */
Result<ExportSnapshot> Library::GetExportSnapshot() const {
    const auto handle = Snapshot();
#ifndef XOS_DLL_NO_NATIVE_LOADER
    if (handle) {
        auto cached = std::atomic_load_explicit(&handle->exports_, std::memory_order_acquire);
        if (cached) {
            if (auto status = Detail::ValidateCachedExports(handle->native_.get()); !status) {
                return Result<ExportSnapshot>::Failure(std::move(status).GetError());
            }
            return Result<ExportSnapshot>::Success(std::move(cached));
        }
    }
#endif

    // Let the backend distinguish an unloaded image from an unsupported operation.
    auto exports = Detail::ReadExports(handle ? handle->native_.get() : nullptr);
    if (!exports) {
        return Result<ExportSnapshot>::Failure(std::move(exports).GetError());
    }
    ExportSnapshot parsed =
        std::make_shared<const std::vector<Export>>(std::move(exports).GetValue());
#ifndef XOS_DLL_NO_NATIVE_LOADER
    // Concurrent first readers may parse independently. Publish only one successful snapshot
    // without holding a lock across platform reader or loader calls.
    ExportSnapshot expected;
    if (!std::atomic_compare_exchange_strong_explicit(
            &handle->exports_,
            &expected,
            parsed,
            std::memory_order_acq_rel,
            std::memory_order_acquire)) {
        return Result<ExportSnapshot>::Success(std::move(expected));
    }
#endif
    return Result<ExportSnapshot>::Success(std::move(parsed));
}

/**
 * @brief Resolve an exact, null-free name with the native loader.
 * @param name Native symbol name.
 * @return Borrowed address, or a diagnostic.
 */
Result<void*> Library::GetAddress(std::string_view name) const {
    const auto handle = Snapshot();
    return ResolveAddress(handle.get(), name);
}

/**
 * @brief Resolve a symbol using the platform backend.
 * @param symbol Name, version or ordinal identifying the export.
 * @return Borrowed address, or a diagnostic.
 */
Result<void*> Library::GetAddress(const Export& symbol) const {
    const auto handle = Snapshot();
    return ResolveAddress(handle.get(), symbol);
}

/**
 * @brief Acquire a stable native reference without running loader code under an atomic lock.
 * @return Owning snapshot, or an empty result after unload or on targets without a loader.
 */
std::shared_ptr<Detail::LoadedImage> Library::Snapshot() const noexcept {
#ifdef XOS_DLL_NO_NATIVE_LOADER
    return {};
#else
    return std::atomic_load_explicit(&handle_, std::memory_order_acquire);
#endif
}

/**
 * @brief Publish a new handle before any code can run to release the old one.
 * @param replacement Reference to publish, or empty to unload.
 * @return Detached prior reference.
 */
std::shared_ptr<Detail::LoadedImage> Library::ExchangeHandle(
    std::shared_ptr<Detail::LoadedImage> replacement) noexcept {
#ifdef XOS_DLL_NO_NATIVE_LOADER
    static_cast<void>(replacement);
    return {};
#else
    return std::atomic_exchange_explicit(
        &handle_, std::move(replacement), std::memory_order_acq_rel);
#endif
}

/**
 * @brief Terminate a symbol name and pass it to the platform backend.
 * @param handle Borrowed loaded image, possibly null.
 * @param name Native symbol name.
 * @return Borrowed address or an error.
 */
Result<void*> Library::ResolveAddress(const Detail::LoadedImage* handle, std::string_view name) {
    if (!handle || name.empty()) {
        return Detail::Find(handle ? handle->native_.get() : nullptr, {});
    }

    // A view may refer to a substring. Supply a terminator without allocating for short names.
    char buffer[128];
    if (name.size() < sizeof(buffer)) {
        std::memcpy(buffer, name.data(), name.size());
        buffer[name.size()] = '\0';
        return Detail::Find(handle->native_.get(), {std::string_view(buffer, name.size())});
    }
    const std::string terminated(name);
    return Detail::Find(handle->native_.get(), {terminated});
}

/**
 * @brief Resolve a platform symbol without reacquiring the handle.
 * @param handle Borrowed loaded image, possibly null.
 * @param symbol Name, version or ordinal identifying the export.
 * @return Borrowed address or an error.
 */
Result<void*> Library::ResolveAddress(const Detail::LoadedImage* handle, const Export& symbol) {
    return Detail::Find(
        handle ? handle->native_.get() : nullptr,
        {symbol.name_, symbol.ordinal_, symbol.version_, symbol.is_default_version_});
}

}  // namespace XOS::Dll
