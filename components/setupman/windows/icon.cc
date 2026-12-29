/**
 * @file icon.cc
 * @brief Converts an ICO directory into a Windows executable resource group.
 */

#include "icon.h"

#include <cstring>
#include <fstream>
#include <memory>
#include <vector>

#include <windows.h>

namespace XOS::SetupMan::Detail {

namespace {

/**
 * @brief Abort an incomplete resource update during exception unwinding.
 * @param update Owned resource update handle.
 */
void Discard(HANDLE update) noexcept {
    EndUpdateResourceW(update, TRUE);
}

}

/**
 * @brief Replace file offsets with resource identifiers and commit all resolutions.
 * @param executable Writable template without appended archive data.
 * @param icon Local ICO path.
 * @throws std::exception For malformed offsets, invalid images or failed resource updates.
 */
void SetIcon(const fs::path& executable, const fs::path& icon) {
    /*
     * Bound the input before allocating and read unaligned directory fields by copy.
     */
    const auto size = fs::file_size(icon);
    Require(size >= 22 && size <= 32 * 1024 * 1024, "Invalid ICO size");
    std::vector<BYTE> data(static_cast<size_t>(size));
    std::ifstream     input(icon, std::ios::binary);
    input.read(reinterpret_cast<char*>(data.data()), data.size());
    WORD count = 0;
    std::memcpy(&count, data.data() + 4, 2);
    Require(
        input.good() && count > 0 && count <= 256 && 6 + 16 * count <= size,
        "Invalid ICO directory");

    /*
     * Each 16-byte file entry becomes a 14-byte resource entry with a WORD index.
     */
    std::vector<BYTE> group(6 + 14 * count);
    std::memcpy(group.data(), data.data(), 6);
    std::unique_ptr<void, decltype(&Discard)> update(
        BeginUpdateResourceW(executable.c_str(), FALSE), &Discard);
    Require(update != nullptr, "Cannot open installer resources");
    for (WORD index = 0; index < count; ++index) {
        /*
         * Read this image's byte range and assign a one-based resource id.
         */
        const auto* item   = data.data() + 6 + 16 * index;
        auto*       record = group.data() + 6 + 14 * index;
        const WORD  id     = index + 1;
        DWORD       length = 0;
        DWORD       offset = 0;
        std::memcpy(&length, item + 8, 4);
        std::memcpy(&offset, item + 12, 4);
        Require(
            offset >= 6 + 16 * count && offset <= size && length <= size - offset && length >= 8,
            "Invalid ICO image range");
        std::memcpy(record, item, 12);
        std::memcpy(record + 12, &id, 2);
        Require(
            UpdateResourceW(
                update.get(), RT_ICON, MAKEINTRESOURCEW(id), 0, data.data() + offset, length),
            "Cannot add icon image");
    }
    Require(
        UpdateResourceW(
            update.get(),
            RT_GROUP_ICON,
            MAKEINTRESOURCEW(1),
            0,
            group.data(),
            static_cast<DWORD>(group.size())),
        "Cannot add icon group");
    Require(EndUpdateResourceW(update.release(), FALSE), "Cannot commit icon resources");
}

}
