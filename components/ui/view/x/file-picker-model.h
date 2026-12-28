/**
 * @file file-picker-model.h
 * @brief Stores filesystem snapshots and a searchable, sorted visible projection.
 */

#ifndef NXR_UI_VIEW_X_FILE_PICKER_MODEL_H
#define NXR_UI_VIEW_X_FILE_PICKER_MODEL_H

#include "file-picker-options.h"

#include <optional>
#include <span>
#include <stop_token>
#include <string_view>
#include <utility>

namespace XOS::UI::Detail {

/** @brief Copies a filesystem path as UTF-8 for desktop input and rendering. */
std::string PickerPathText(const std::filesystem::path& path);

/** @brief Converts the browser's UTF-8 input to a native filesystem path. */
std::filesystem::path PickerPath(std::string_view text);

/** @brief Returns the display format of an image supported by file previews. */
std::string_view PickerImageKind(const std::filesystem::path& path);

/** @brief Checks whether a leaf can name a new file or folder on this platform. */
bool IsPickerLeaf(const std::filesystem::path& leaf);

/** @brief Checks an ordinary filename against the selected extension filter. */
bool MatchesPickerExtensions(
    const std::filesystem::path& path,
    std::span<const std::string> suffixes,
    bool                         allowWildcard = false);

/** @brief Reads the system home location, returning an empty path when unavailable. */
std::filesystem::path PickerHome();

/** @brief Return desktop shortcuts using platform directory settings when available. */
std::vector<std::pair<std::string_view, std::filesystem::path>> PickerUserDirectories();

/** @brief Identifies the active details column for the current sort. */
enum class PickerSort {
    NAME,
    MODIFIED,
    SIZE
};

/** @brief Metadata for one file or folder in the directory snapshot. */
struct PickerEntry {
    /** @brief Name in its native filesystem encoding. */
    std::filesystem::path filename_;
    /** @brief UTF-8 display name. */
    std::string name_;
    /** @brief Lowercase key used for sorting and filtering. */
    std::string key_;
    /** @brief Modification timestamp when readable. */
    std::optional<std::filesystem::file_time_type> modified_;
    /** @brief File byte count when readable. */
    std::optional<std::uintmax_t> bytes_;
    /** @brief True when this entry can be browsed. */
    bool directory_;
    /** @brief True when the operating system considers this entry hidden. */
    bool hidden_;
};

/** @brief Owns only data for the current directory, with views supplied by the caller. */
class FilePickerModel final {
public:

    /** @brief Read a directory transactionally, keeping the previous snapshot on failure. */
    [[nodiscard]] std::error_code Read(
        const std::filesystem::path& path,
        std::stop_token              stop = {});

    /** @brief Replace the visibility projection using the current query and sort. */
    void Project(
        std::string_view             query,
        bool                         hidden,
        bool                         directoriesOnly,
        const FilePickerFilter*      filter,
        std::span<const std::string> allowed,
        PickerSort                   sort,
        bool                         reverse);

    /** Sort only the existing projection. The underlying entries retain their addresses. */
    void Sort(PickerSort sort, bool reverse);

    /** @brief Return the current absolute directory. */
    [[nodiscard]] const std::filesystem::path& Directory() const noexcept {
        return directory_;
    }

    /** @brief Return the number of projected rows. */
    [[nodiscard]] std::size_t Count() const noexcept {
        return visible_.size();
    }

    /** @brief Return the projected row at a valid index. */
    [[nodiscard]] const PickerEntry& At(std::size_t row) const {
        return entries_[visible_[row]];
    }

    /** @brief Return metadata for the supplied native leaf in this snapshot. */
    [[nodiscard]] const PickerEntry* Find(const std::filesystem::path& filename) const;

private:

    /** @brief Absolute directory corresponding to the current snapshot. */
    std::filesystem::path directory_;
    /** @brief Owning collection of the directory entries. */
    std::vector<PickerEntry> entries_;
    /** @brief Indices of visible entries, in presentation order. */
    std::vector<std::size_t> visible_;
};

}

#endif
