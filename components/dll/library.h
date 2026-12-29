/**
 * @file library.h
 * @brief Loads native libraries and resolves typed entry points at runtime.
 */

#ifndef XOS_DLL_LIBRARY_H
#define XOS_DLL_LIBRARY_H

#include "system-support.h"
#include "error.h"
#include "export.h"
#include "common/types/result.h"

#include <atomic>
#include <filesystem>
#include <memory>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace XOS::Dll {

/**
 * @brief Operation result carrying a portable status and diagnostic on failure.
 */
template <class T>
using Result = Common::Result<T, Error>;

/**
 * @brief Owns immutable export metadata without retaining the loaded image.
 */
using ExportSnapshot = std::shared_ptr<const std::vector<Export>>;

namespace Detail {

struct LoadedImage;

}  // namespace Detail

/**
 * @brief Owns a native loader reference to a dynamic library.
 * @details Both pinned functions and created objects retain their own loader reference.
 *          Enumeration, pinned lookups and object creation can run concurrently with Unload()
 *          and observe the handle before or after it is cleared. Synchronize moves and
 *          destruction against other operations on the same Library. When using borrowed
 *          symbols, synchronize both the lookup and subsequent use against Unload().
 */
class Library final {
public:

    /**
     * @brief Create an empty library.
     */
    Library() = default;

    /**
     * @brief Transfer ownership, leaving the source empty.
     * @param other Library to move from.
     */
    Library(Library&& other) noexcept;

    /**
     * @brief Release current ownership and take ownership from another library.
     * @param other Library to move from.
     * @return This library.
     */
    Library& operator=(Library&& other) noexcept;

    /**
     * @brief Load a native library at an absolute or working-directory-relative file path.
     * @param path Path to a library for the current process architecture.
     * @return Loaded library, UNSUPPORTED, or a diagnostic.
     * @throws std::bad_alloc If allocating path or handle storage fails.
     */
    [[nodiscard]] static Result<Library> Load(const std::filesystem::path& path);

    /**
     * @brief Check whether this instance owns a loader reference.
     * @return True after a successful load until ownership is moved or released.
     */
    [[nodiscard]] bool IsLoaded() const noexcept;

    /**
     * @brief Release this instance's ownership and invalidate its borrowed addresses.
     * @details Pinned functions, live objects and other loader references can defer native unload.
     */
    void Unload() noexcept;

    /**
     * @brief Enumerate entries declared by this image's native export metadata.
     * @return Owned export records, UNSUPPORTED, or a diagnostic.
     * @throws std::bad_alloc If export storage cannot be allocated.
     */
    [[nodiscard]] Result<std::vector<Export>> EnumerateExports() const;

    /**
     * @brief Share the export metadata for the current load.
     * @details Successful reads are reused. An acquired snapshot stays readable after Unload().
     * @return Immutable export records, UNSUPPORTED, or a diagnostic.
     * @throws std::bad_alloc If first reading the metadata or constructing a diagnostic fails.
     */
    [[nodiscard]] Result<ExportSnapshot> GetExportSnapshot() const;

    /**
     * @brief Resolve a loader symbol by its exact name.
     * @param name Nonempty symbol name without embedded nulls.
     * @return Borrowed address, UNSUPPORTED, or another error. An ELF symbol can have value zero.
     * @throws std::bad_alloc If constructing the name or a diagnostic fails.
     */
    [[nodiscard]] Result<void*> GetAddress(std::string_view name) const;

    /**
     * @brief Resolve the exact identity of an enumerated symbol.
     * @param symbol Export record from this library, including version or ordinal if applicable.
     * @return Borrowed address valid while this instance owns its reference, or an error.
     * @throws std::bad_alloc If constructing a diagnostic fails.
     */
    [[nodiscard]] Result<void*> GetAddress(const Export& symbol) const;

    /**
     * @brief Resolve and cast a named or enumerated symbol to a function pointer.
     * @tparam Function Exact function pointer type, including the calling convention.
     * @tparam Symbol A name convertible to string_view, or Export.
     * @param symbol Lookup identity passed to GetAddress().
     * @return Borrowed callable pointer or an error, including UNSUPPORTED or a data export.
     * @throws std::bad_alloc If constructing the name or a diagnostic fails.
     * @pre The caller knows and matches the exported function's ABI.
     */
    template <class Function, class Symbol>
        requires(std::is_pointer_v<Function> && std::is_function_v<std::remove_pointer_t<Function>>)
    [[nodiscard]] Result<Function> GetFunction(const Symbol& symbol) const {
        const auto handle = Snapshot();
        return ResolveFunction<Function>(handle.get(), symbol);
    }

    /**
     * @brief Resolve a function and keep the image loaded while its pointer is owned.
     * @tparam Function Exact function pointer type, including the calling convention.
     * @tparam Symbol A name convertible to string_view, or Export.
     * @param symbol Name or enumerated symbol to resolve.
     * @return Shared owner of the function address, UNSUPPORTED, or another error.
     * @details Use get() to call the function. Copies share one loader reference. The last
     *          owner can release that reference on any thread.
     * @throws std::bad_alloc If constructing the name or a diagnostic fails.
     * @pre The caller knows and matches the exported function's ABI.
     */
    template <class Function, class Symbol>
        requires(std::is_pointer_v<Function> && std::is_function_v<std::remove_pointer_t<Function>>)
    [[nodiscard]] Result<std::shared_ptr<std::remove_pointer_t<Function>>> PinFunction(
        const Symbol& symbol) const {
        using Owner = std::shared_ptr<std::remove_pointer_t<Function>>;

        auto       handle   = Snapshot();
        const auto function = ResolveFunction<Function>(handle.get(), symbol);
        if (!function) {
            return Result<Owner>::Failure(function.GetError());
        }

        // The alias shares native ownership and exposes the typed address through get().
        return Result<Owner>::Success(Owner(std::move(handle), function.GetValue()));
    }

    /**
     * @brief Create an object through a factory and pair it with the library's destroy function.
     * @tparam T Interface or opaque object type shared with the library.
     * @param createName Export with signature T*().
     * @param destroyName Export with signature void(T*).
     * @return Owned object pinning the library through destruction, UNSUPPORTED, or another error.
     * @throws std::bad_alloc If allocating result storage fails.
     * @pre Both exports use the platform default C calling convention and must not throw.
     *      Host and plugin must agree on the ABI of any shared C++ interface.
     */
    template <class T>
    [[nodiscard]] Result<std::shared_ptr<T>> CreateObject(
        std::string_view createName,
        std::string_view destroyName) const {
        // Both entry points must come from the same image, even if Unload() races with lookup.
        auto       handle = Snapshot();
        const auto create = ResolveFunction<T* (*)()>(handle.get(), createName);
        if (!create) {
            return Result<std::shared_ptr<T>>::Failure(create.GetError());
        }
        const auto destroy = ResolveFunction<void (*)(T*)>(handle.get(), destroyName);
        if (!destroy) {
            return Result<std::shared_ptr<T>>::Failure(destroy.GetError());
        }

        auto* object = create.GetValue()();
        if (!object) {
            return Result<std::shared_ptr<T>>::Failure("Library factory returned null");
        }
        return Result<std::shared_ptr<T>>::Success(
            std::shared_ptr<T>(
                object,
                [handle  = std::move(handle),
                 release = destroy.GetValue()](T* value) mutable noexcept {
                    // Release the module after destruction even if weak object references remain.
                    const auto keepAlive = std::move(handle);
                    release(value);
                }));
    }

private:

    /**
     * @brief Acquire an owning snapshot of the current native handle.
     * @return Shared reference, or empty when unloaded or unsupported.
     */
    [[nodiscard]] std::shared_ptr<Detail::LoadedImage> Snapshot() const noexcept;

    /**
     * @brief Publish a replacement reference and return the previous one.
     * @param replacement New owner, or empty to detach this instance.
     * @return Prior reference, with native teardown deferred until it is released.
     */
    std::shared_ptr<Detail::LoadedImage> ExchangeHandle(
        std::shared_ptr<Detail::LoadedImage> replacement) noexcept;

    /**
     * @brief Resolve a name using a caller-owned snapshot.
     * @param handle Borrowed loaded image, or null for an empty snapshot.
     * @param name Native symbol name.
     * @return Borrowed symbol address or an error.
     */
    static Result<void*> ResolveAddress(const Detail::LoadedImage* handle, std::string_view name);

    /**
     * @brief Resolve an export record using a caller-owned snapshot.
     * @param handle Borrowed loaded image, or null for an empty snapshot.
     * @param symbol Name, version or ordinal identifying the export.
     * @return Borrowed symbol address or an error.
     */
    static Result<void*> ResolveAddress(const Detail::LoadedImage* handle, const Export& symbol);

    /**
     * @brief Resolve and type-check a function using a caller-owned snapshot.
     * @tparam Function Exact function pointer type.
     * @tparam Symbol A name convertible to string_view, or Export.
     * @param handle Borrowed loaded image, or null for an empty snapshot.
     * @param symbol Name or enumerated symbol to resolve.
     * @return Borrowed callable pointer or an error.
     */
    template <class Function, class Symbol>
        requires(std::is_pointer_v<Function> && std::is_function_v<std::remove_pointer_t<Function>>)
    [[nodiscard]] static Result<Function> ResolveFunction(
        const Detail::LoadedImage* handle,
        const Symbol&              symbol) {
        const auto address = ResolveAddress(handle, symbol);
        if (!address) {
            return Result<Function>::Failure(address.GetError());
        }
        if constexpr (std::is_same_v<Symbol, Export>) {
            if (symbol.kind_ == ExportKind::DATA) {
                return Result<Function>::Failure("The export describes data");
            }
        }
        if (!address.GetValue()) {
            return Result<Function>::Failure("Function address is null");
        }
        return Result<Function>::Success(reinterpret_cast<Function>(address.GetValue()));
    }

    /**
     * @brief Native reference accessed through the snapshot and exchange operations.
     */
#if defined(__cpp_lib_atomic_shared_ptr)
    std::atomic<std::shared_ptr<Detail::LoadedImage>> handle_;
#else
    std::shared_ptr<Detail::LoadedImage> handle_;
#endif
};

}  // namespace XOS::Dll

#endif  // XOS_DLL_LIBRARY_H
