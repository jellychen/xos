/**
 * @file archive.cc
 * @brief Validates and indexes read-only mapped ROF archives.
 */

#include "archive.h"
#include "archive-data.h"
#include "format.h"
#include "path.h"

#include <algorithm>
#include <bit>
#include <limits>
#include <optional>
#include <utility>

namespace XOS::Rof {
namespace {

/**
 * @brief Validate a public archive path and remove its optional root slash.
 * @param utf8 Borrowed generic UTF-8 path spelling.
 * @return Borrowed index key, including an empty key for the root, or an empty optional.
 */
std::optional<std::string_view> ParseArchivePath(std::u8string_view utf8) noexcept {
    auto path = Detail::Utf8Bytes(utf8);
    if (path.starts_with('/')) {
        path.remove_prefix(1);
    }
    if (!path.empty() && !Detail::IsRelativePath(path)) {
        return std::nullopt;
    }
    return path;
}

/**
 * @brief Index one archive while keeping all names and payloads borrowed from the mapping.
 * @param data Archive under construction.
 * @return Empty status or an invalid archive error.
 */
std::error_code BuildIndex(Detail::ArchiveData& data) {
    using namespace Detail;

    // The footer and header have fixed positions even in an empty archive.
    const auto bytes = data.mapping_.Bytes();
    if (bytes.size() < kMagic.size() + kFooterSize ||
        !std::equal(kMagic.begin(), kMagic.end(), bytes.begin())) {
        return BadArchive();
    }
    const auto footer      = bytes.last(kFooterSize);
    const auto indexOffset = Load<std::uint64_t>(footer.data());
    const auto entryCount  = Load<std::uint64_t>(footer.data() + 8);
    const auto dataEnd     = bytes.size() - kFooterSize;
    if (indexOffset < kMagic.size() || indexOffset > dataEnd ||
        entryCount > (dataEnd - indexOffset) / (kRecordSize + 1) ||
        entryCount > data.entries_.max_size()) {
        return BadArchive();
    }

    // Payloads occupy consecutive ranges in the same order as the index records.
    auto index   = bytes.subspan(indexOffset, dataEnd - indexOffset);
    auto payload = bytes.subspan(kMagic.size(), indexOffset - kMagic.size());
    data.entries_.reserve(static_cast<std::size_t>(entryCount));
    for (std::uint64_t i = 0; i < entryCount; ++i) {
        if (index.size() < kRecordSize) {
            return BadArchive();
        }
        const auto pathSize = Load<std::uint32_t>(index.data());
        const auto kind     = static_cast<StorageKind>(Load<std::uint32_t>(index.data() + 4));
        const auto size     = Load<std::uint64_t>(index.data() + 8);
        const auto stored   = Load<std::uint64_t>(index.data() + 16);
        const auto modified = std::bit_cast<std::int64_t>(Load<std::uint64_t>(index.data() + 24));
        if (pathSize > index.size() - kRecordSize || stored > payload.size()) {
            return BadArchive();
        }

        // Table entries are validated on demand so mounting need not touch file data pages.
        switch (kind) {
        case StorageKind::DIRECTORY:
            if (size != 0 || stored != 0) {
                return BadArchive();
            }
            break;
        case StorageKind::RAW:
            if (stored != size) {
                return BadArchive();
            }
            break;
        case StorageKind::BLOCKS:
            if (size == 0 || CountBlocks(size) * sizeof(std::uint64_t) >= stored ||
                stored - CountBlocks(size) * sizeof(std::uint64_t) >= size) {
                return BadArchive();
            }
            break;
        default: return BadArchive();
        }

        // Index keys are views into the checked, read-only name records.
        const std::string_view path(
            reinterpret_cast<const char*>(index.data() + kRecordSize), pathSize);
        if (!IsRelativePath(path)) {
            return BadArchive();
        }
        Entry entry{
            .size_     = size,
            .modified_ = {},
            .kind_     = kind,
            .payload_  = payload.first(stored),
        };
        if (modified != kNoTime) {
            entry.modified_ = std::chrono::sys_time<std::chrono::milliseconds>(
                std::chrono::milliseconds(modified));
        }
        if (!data.entries_.emplace(path, std::move(entry)).second) {
            return BadArchive();
        }
        index   = index.subspan(kRecordSize + pathSize);
        payload = payload.subspan(stored);
    }

    if (!index.empty() || !payload.empty()) {
        return BadArchive();
    }

    // Validate immediate parents, then index the path order without duplicating names or metadata.
    data.sorted_entries_.reserve(data.entries_.size());
    for (const auto& record : data.entries_) {
        const auto& path  = record.first;
        const auto  slash = path.rfind('/');
        if (slash != std::string_view::npos) {
            const auto parent = data.entries_.find(path.substr(0, slash));
            if (parent == data.entries_.end() || parent->second.kind_ != StorageKind::DIRECTORY) {
                return BadArchive();
            }
        }
        data.sorted_entries_.push_back(&record);
    }
    std::sort(
        data.sorted_entries_.begin(),
        data.sorted_entries_.end(),
        [](const auto* left, const auto* right) { return left->first < right->first; });
    return {};
}

}  // namespace

/**
 * @brief Adopt a validated, shared archive index and its mapping.
 * @param data Owning immutable archive state.
 */
Archive::Archive(std::shared_ptr<const Detail::ArchiveData> data) noexcept
    : data_(std::move(data)) {
}

/**
 * @brief Map an archive and build its directory index.
 * @param path Native archive path.
 * @return Open archive or an I/O, size or format error.
 * @throws std::bad_alloc If index storage cannot be allocated.
 */
Result<Archive> Archive::Open(const std::filesystem::path& path) {
    auto mapping = XOS::Common::MappedFile::Open(path, std::numeric_limits<std::size_t>::max());
    if (!mapping) {
        return Result<Archive>::Failure(mapping.GetError());
    }
    auto data = std::make_shared<Detail::ArchiveData>(
        Detail::ArchiveData{std::move(mapping).GetValue(), {}, {}});
    if (const auto error = BuildIndex(*data)) {
        return Result<Archive>::Failure(error);
    }
    return Result<Archive>::Success(Archive(std::move(data)));
}

/**
 * @brief Look up a validated spelling in the immutable index.
 * @param path Validated archive-relative name.
 * @return Borrowed entry or a path error.
 */
Result<const Detail::Entry*> Archive::Find(std::string_view path) const {
    if (!data_) {
        return Result<const Detail::Entry*>::Failure(
            std::make_error_code(std::errc::bad_file_descriptor));
    }
    const auto it = data_->entries_.find(path);
    if (it == data_->entries_.end()) {
        return Result<const Detail::Entry*>::Failure(
            std::make_error_code(std::errc::no_such_file_or_directory));
    }
    return Result<const Detail::Entry*>::Success(&it->second);
}

/**
 * @brief Look up metadata, with an implicit directory for the root of the archive.
 * @param path Archive-relative name or empty root.
 * @return Metadata snapshot or a path error.
 */
Result<FileInfo> Archive::GetInfo(const std::filesystem::path& path) const {
    const auto utf8     = path.generic_u8string();
    const auto relative = ParseArchivePath(utf8);
    if (!relative) {
        return Result<FileInfo>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    return GetInfoAt(*relative);
}

/**
 * @brief Look up metadata using a borrowed UTF-8 relative path.
 * @param path Path inside the archive or empty root.
 * @return Metadata or a path error.
 */
Result<FileInfo> Archive::GetInfoAt(std::string_view path) const {
    if (path.empty() && data_) {
        return Result<FileInfo>::Success(
            FileInfo{.name_ = {}, .modified_ = {}, .is_directory_ = true});
    }
    const auto found = Find(path);
    if (!found) {
        return Result<FileInfo>::Failure(found.GetError());
    }
    return Result<FileInfo>::Success(found.GetValue()->GetInfo(path));
}

/**
 * @brief Retain the backing archive through a file handle.
 * @param path Archive-relative file name.
 * @return Open file or a path error.
 */
Result<File> Archive::OpenFile(const std::filesystem::path& path) const {
    const auto utf8     = path.generic_u8string();
    const auto relative = ParseArchivePath(utf8);
    if (!relative) {
        return Result<File>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    return OpenFileAt(*relative);
}

/**
 * @brief Open an archive entry by a borrowed UTF-8 path.
 * @param path Path inside the archive.
 * @return Read handle or a path error.
 */
Result<File> Archive::OpenFileAt(std::string_view path) const {
    if (path.empty() && data_) {
        return Result<File>::Failure(std::make_error_code(std::errc::is_a_directory));
    }
    const auto found = Find(path);
    if (!found) {
        return Result<File>::Failure(found.GetError());
    }
    if (found.GetValue()->kind_ == Detail::StorageKind::DIRECTORY) {
        return Result<File>::Failure(std::make_error_code(std::errc::is_a_directory));
    }
    return Result<File>::Success(File(
        std::shared_ptr<const Detail::Entry>(data_, found.GetValue()),
        found.GetValue()->GetInfo(path)));
}

/**
 * @brief Collect the direct children of a directory.
 * @param directory Archive-relative directory or empty root.
 * @return Owned child entries or a path or archive error.
 */
Result<std::vector<DirectoryEntry>> Archive::List(const std::filesystem::path& directory) const {
    const auto utf8     = directory.generic_u8string();
    const auto relative = ParseArchivePath(utf8);
    if (!relative) {
        return Result<std::vector<DirectoryEntry>>::Failure(
            std::make_error_code(std::errc::invalid_argument));
    }
    return ListAt(*relative);
}

/**
 * @brief Collect direct children using the ordered archive index.
 * @param directory Validated UTF-8 directory path or empty root.
 * @return Owning child entries or a path error.
 */
Result<std::vector<DirectoryEntry>> Archive::ListAt(std::string_view directory) const {
    std::vector<DirectoryEntry> children;
    const auto status = VisitAt(directory, false, [&children](const DirectoryEntry& entry) {
        children.push_back(entry);
        return true;
    });
    if (!status) {
        return Result<std::vector<DirectoryEntry>>::Failure(status.GetError());
    }
    return Result<std::vector<DirectoryEntry>>::Success(std::move(children));
}

/**
 * @brief Feed indexed descendants to a caller without collecting the whole subtree.
 * @param directory Archive-relative directory or empty root.
 * @param visitor Callback returning false to stop.
 * @return Success or a path or archive error.
 * @throws Any exception raised by the callback.
 */
Result<void> Archive::Walk(const std::filesystem::path& directory, const EntryVisitor& visitor)
    const {
    const auto utf8     = directory.generic_u8string();
    const auto relative = ParseArchivePath(utf8);
    if (!visitor || !relative) {
        return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    return VisitAt(*relative, true, visitor);
}

/**
 * @brief Iterate the sorted prefix range belonging to a checked directory.
 * @param directory Validated relative name or empty root.
 * @param recursive Whether to include nested descendants.
 * @param visitor Callback borrowing each entry for the duration of its call.
 * @return Success, including early stop, or a path or archive error.
 */
Result<void>
Archive::VisitAt(std::string_view directory, bool recursive, const EntryVisitor& visitor) const {
    if (!data_) {
        return Result<void>::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    // Keep the mapping alive even if a callback assigns a different archive to the caller's handle.
    const auto data = data_;
    if (!directory.empty()) {
        const auto found = Find(directory);
        if (!found) {
            return Result<void>::Failure(found.GetError());
        }
        if (found.GetValue()->kind_ != Detail::StorageKind::DIRECTORY) {
            return Result<void>::Failure(std::make_error_code(std::errc::not_a_directory));
        }
    }

    std::string prefix(directory);
    if (!prefix.empty()) {
        prefix += '/';
    }
    const auto compareKey = [](const auto* entry, std::string_view key) {
        return entry->first < key;
    };
    const auto  end = data->sorted_entries_.end();
    auto        it  = std::lower_bound(data->sorted_entries_.begin(), end, prefix, compareKey);
    std::string nextSibling;

    // Descendants form a contiguous range beginning with the component followed by '/'.
    while (it != end && (*it)->first.starts_with(prefix)) {
        const auto& [path, entry] = **it;
        if (!recursive) {
            const auto slash = path.find('/', prefix.size());
            if (slash != std::string_view::npos) {
                // '0' is the byte after '/', giving the first key beyond this subtree.
                nextSibling.assign(path.substr(0, slash));
                nextSibling += '0';
                it = std::lower_bound(it + 1, end, nextSibling, compareKey);
                continue;
            }
        }
        if (!visitor({Detail::PathFromUtf8(path), entry.GetInfo(path)})) {
            break;
        }
        ++it;
    }
    return Result<void>::Success();
}

}  // namespace XOS::Rof
