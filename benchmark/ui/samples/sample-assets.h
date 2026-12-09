/**
 * @file sample-assets.h
 * @brief Resolves resources used by the installable desktop UI samples.
 */

#ifndef NXR_BENCHMARK_UI_SAMPLE_ASSETS_H
#define NXR_BENCHMARK_UI_SAMPLE_ASSETS_H

#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>

namespace XOS::UI::Sample {

/**
 * @brief Locate an installed sample resource directory or its development counterpart.
 * @param executable Launch path provided by the process.
 * @param directory Sample path relative to the shared resource root.
 * @param development Source directory used by build-tree and ad hoc demo launches.
 * @return Directory to read, including an explicit override even if its assets are missing.
 */
inline std::filesystem::path ResolveSampleAssets(
    const char* executable, std::string_view directory, std::string_view development) {
    // The release runner pins the resource root so missing package files fail visibly.
#if defined(_WIN32)
    const wchar_t* configured = _wgetenv(L"NXR_UI_SAMPLE_ROOT");
#else
    const char* configured = std::getenv("NXR_UI_SAMPLE_ROOT");
#endif
    if (configured && *configured) {
        return std::filesystem::path(configured) / directory;
    }

    std::error_code error;
    const auto binary = std::filesystem::canonical(executable, error);
    if (!error) {
        const auto installed = binary.parent_path().parent_path() / "share/nxr-ui" / directory;
        if (std::filesystem::is_directory(installed, error)) {
            return installed;
        }
    }
    return std::filesystem::path(std::u8string(development.begin(), development.end()));
}

}

#endif
