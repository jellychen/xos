/**
 * @file files.cc
 * @brief Locates Windows system and per-user font folders using native wide paths.
 */

#include "../files.h"

#include <windows.h>
#include <shlobj.h>

namespace XOS::SystemFonts::Detail {

/**
 * @brief Resolves redirected folders without assuming a system drive or user profile.
 * @return Owned paths found in the Windows and local application font directories.
 * @throws std::bad_alloc If directory traversal cannot allocate path storage.
 */
Files Discover() {
    /*
     * The shell owns the folder mapping. SHGetFolderPathW writes into caller-owned storage.
     */
    Files   files;
    wchar_t folder[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_FONTS, nullptr, SHGFP_TYPE_CURRENT, folder))) {
        Scan(files, folder);
    }

    /*
     * Fonts installed for one account reside outside the machine-wide fonts folder.
     */
    if (SUCCEEDED(
            SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, folder))) {
        Scan(files, std::filesystem::path(folder) / L"Microsoft" / L"Windows" / L"Fonts");
    }
    return files;
}

}
