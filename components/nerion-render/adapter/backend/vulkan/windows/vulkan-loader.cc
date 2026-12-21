/**
 * @file vulkan-loader.cc
 * @brief Keeps a Windows application loadable when only its ANGLE driver is installed.
 */

#include "vulkan-loader.h"

#include <memory>
#include <stdexcept>
#include <type_traits>

#include <windows.h>

namespace XOS::Nerion::Detail {

/*
 * Vulkan contexts share the loader trampolines. Each call dispatches using its own Vulkan handle.
 */
#define NXR_RENDER_DEFINE_VULKAN(name) PFN_##name name{};
NXR_RENDER_WINDOWS_VULKAN_FUNCTIONS(NXR_RENDER_DEFINE_VULKAN)
#undef NXR_RENDER_DEFINE_VULKAN

/**
 * @brief Resolve loader exports exactly once and release the module after all renderer owners.
 * @throws std::runtime_error If the loader or a required export is unavailable.
 */
void LoadWindowsVulkan() {
    /*
     * Static initialization serializes concurrent devices and permits retry after a failed load.
     */
    static const auto library = [] {
        using Module = std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(&FreeLibrary)>;
        Module module{
            LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), FreeLibrary};
        if (!module) {
            throw std::runtime_error("The Windows Vulkan loader vulkan-1.dll is unavailable");
        }

        /*
         * Publish the dispatch table before returning the first context to any caller.
         */
#define NXR_RENDER_LOAD_VULKAN(name)                                                  \
    name = reinterpret_cast<PFN_##name>(GetProcAddress(module.get(), #name));         \
    if (!name) {                                                                      \
        throw std::runtime_error("Missing Windows Vulkan loader entry point " #name); \
    }
        NXR_RENDER_WINDOWS_VULKAN_FUNCTIONS(NXR_RENDER_LOAD_VULKAN)
#undef NXR_RENDER_LOAD_VULKAN
        return module;
    }();
}

}  // namespace XOS::Nerion::Detail
