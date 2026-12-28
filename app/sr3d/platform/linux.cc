/**
 * @file linux.cc
 * @brief Supply desktop Linux process paths and locale defaults to shared UI code.
 */

#include "platform.h"
#include "../components/res/assets.h"
#include "../components/res/languages.h"

#include <array>
#include <cstdlib>
#include <string_view>

namespace XOS::Sr3d::Detail {

/**
 * @brief Resolve the installed assets independently of the shell working directory.
 * @return Executable-relative assets or an empty path on failure.
 */
std::filesystem::path FindAssets() {
    std::error_code error;
    const auto      executable = std::filesystem::read_symlink("/proc/self/exe", error);
    return error ? std::filesystem::path{} : executable.parent_path() / "assets";
}

/**
 * @brief Read the first active message locale without changing global C library state.
 * @return A supported catalog ID.
 */
std::string GetSystemLanguage() {
    for (const auto key : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        const auto* value = std::getenv(key);
        if (!value || !*value) {
            continue;
        }
        const auto catalog = CatalogFor(value);
        return catalog.empty() ? "en" : std::string(catalog);
    }
    return "en";
}

/**
 * @brief Request a client frame where the compositor allows one.
 * @return True for the shared Linux desktop shell.
 */
bool UsesClientChrome() noexcept {
    return true;
}

/**
 * @brief Leave Wayland and X11 device selection to the shared UI backend.
 * @return A single attempt using the platform GPU.
 */
std::span<const UI::Win32GpuBackend> GraphicsBackends() noexcept {
    static constexpr std::array kDevices = {UI::Win32GpuBackend::NONE};
    return kDevices;
}

}

/**
 * @brief Start the desktop event loop on the process main thread.
 * @return Application exit status.
 */
int main() {
    return XOS::Sr3d::Detail::Launch();
}
