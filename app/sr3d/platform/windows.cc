/**
 * @file windows.cc
 * @brief Resolves Win32 resources and language independently of the working directory.
 */

#include "platform.h"
#include <windows.h>
#include "../components/res/assets.h"
#include <array>

namespace XOS::Sr3d::Detail {

/**
 * @brief Resolve the UTF-16 installation path without code page conversion.
 * @return Asset folder or an empty path if Windows truncated the executable path.
 */
std::filesystem::path FindAssets() {
    /*
     * Allow extended paths including a long user profile directory.
     */
    std::array<wchar_t, 32768> path{};
    const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) {
        return {};
    }
    return std::filesystem::path(path.data()).parent_path() / "assets";
}

/**
 * @brief Select the installed translation matching the system UI script.
 * @return Canonical ID with English fallback.
 */
std::string GetSystemLanguage() {
    /*
     * Taiwan, Hong Kong and Macao share a traditional script catalog.
     */
    const LANGID language = GetUserDefaultUILanguage();
    if (PRIMARYLANGID(language) == LANG_CHINESE) {
        const auto region = SUBLANGID(language);
        return region == SUBLANG_CHINESE_TRADITIONAL || region == SUBLANG_CHINESE_HONGKONG ||
                       region == SUBLANG_CHINESE_MACAU
                   ? "zh-Hant"
                   : "zh";
    }
    switch (PRIMARYLANGID(language)) {
    case LANG_JAPANESE: return "ja";
    case LANG_GERMAN: return "de";
    case LANG_FRENCH: return "fr";
    case LANG_SPANISH: return "es";
    case LANG_KOREAN: return "ko";
    case LANG_ITALIAN: return "it";
    default: return "en";
    }
}

/**
 * @brief Select the native frame layout.
 * @return True on Windows.
 */
bool UsesClientChrome() noexcept {
    return true;
}

/**
 * @brief List platform GPU backends in preference order.
 * @return A static list valid until process exit.
 */
std::span<const UI::Win32GpuBackend> GraphicsBackends() noexcept {
    /*
     * The implicit macOS device uses Metal. Windows tries D3D12 before Vulkan and ANGLE.
     */
    static constexpr std::array kDevices = {
        UI::Win32GpuBackend::D3D,
        UI::Win32GpuBackend::VULKAN,
        UI::Win32GpuBackend::ANGLE_D3D,
        UI::Win32GpuBackend::ANGLE_VULKAN};
    return kDevices;
}
}

/**
 * @brief Start the application without a console window.
 * @param instance Module supplied by Windows.
 * @param previous Reserved previous module.
 * @param line Unused command line.
 * @param show Initial shell display request.
 * @return Process status.
 */
int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR line, int show) {
    return XOS::Sr3d::Detail::Launch();
}
