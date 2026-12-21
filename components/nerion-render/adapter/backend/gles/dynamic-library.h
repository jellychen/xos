/**
 * @file dynamic-library.h
 * @brief Keeps an EGL or GLES dynamic library alive for the lifetime of its dispatch table.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_DYNAMIC_LIBRARY_H
#define NXR_RENDER_ADAPTER_GLES_DYNAMIC_LIBRARY_H

#include <filesystem>

namespace XOS::Nerion::Detail {

/**
 * @brief Keeps an EGL or GLES dynamic library alive for the lifetime of its dispatch table.
 */
class DynamicLibrary final {
public:

    /**
     * @brief Open a native library by absolute path or by its platform search name.
     */
    explicit DynamicLibrary(const std::filesystem::path& file);

    /**
     * @brief Release this library reference.
     */
    ~DynamicLibrary();

    /**
     * @brief Disallows duplicating ownership of the dynamic library handle.
     */
    DynamicLibrary(const DynamicLibrary&) = delete;

    /**
     * @brief Disallows replacing the dynamic library handle by copy.
     */
    DynamicLibrary& operator=(const DynamicLibrary&) = delete;

    /**
     * @brief Resolve an exported function, returning null when the symbol is absent.
     */
    [[nodiscard]] void* Symbol(const char* name) const noexcept;

private:

    /**
     * @brief Platform library handle acquired in the constructor.
     */
    void* handle_;
};

}  // namespace XOS::Nerion::Detail
#endif
