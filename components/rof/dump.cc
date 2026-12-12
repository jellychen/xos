/**
 * @file dump.cc
 * @brief Streams validated archive entries into a private extraction directory.
 */

#include "dump.h"
#include "archive.h"
#include "format.h"
#include "common/files/temporary-directory.h"
#include "common/files/util.h"

#include <algorithm>
#include <vector>

#if defined(_WIN32) && !defined(__CYGWIN__)
#include <windows.h>
#endif

namespace XOS::Rof {
namespace {

namespace fs = std::filesystem;

#if defined(_WIN32) && !defined(__CYGWIN__)
/**
 * @brief Reject Windows device names and components that Win32 would trim or reinterpret.
 * @param name Validated UTF-8 basename of one archive entry.
 * @return True if the basename is safe to create with normal Windows path resolution.
 */
bool IsNativeName(std::string_view name) {
    if (name.back() == '.' || name.back() == ' ' ||
        name.find_first_of("<>\"|?*") != std::string_view::npos ||
        std::any_of(name.begin(), name.end(), [](unsigned char byte) { return byte < 32; })) {
        return false;
    }

    // Device names also match ahead of an extension, including the superscript COM/LPT suffixes.
    std::string stem(name.substr(0, name.find('.')));
    while (!stem.empty() && stem.back() == ' ') {
        stem.pop_back();
    }
    for (auto& byte : stem) {
        if (byte >= 'a' && byte <= 'z') {
            byte -= 'a' - 'A';
        }
    }
    if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" || stem == "CONIN$" ||
        stem == "CONOUT$") {
        return false;
    }
    if (stem.starts_with("COM") || stem.starts_with("LPT")) {
        const auto suffix = std::string_view(stem).substr(3);
        if ((suffix.size() == 1 && suffix.front() >= '0' && suffix.front() <= '9') ||
            suffix == "\xc2\xb9" || suffix == "\xc2\xb2" || suffix == "\xc2\xb3") {
            return false;
        }
    }
    return true;
}
#endif

/**
 * @brief Write one archive entry into the private tree, refusing native name collisions.
 * @param archive Open archive.
 * @param entry Entry returned by the archive walker.
 * @param root Private extraction directory.
 * @param buffer Reusable scratch buffer allocated on the first compressed file.
 * @return Empty status or an archive, filesystem or collision error.
 */
std::error_code WriteEntry(
    const Archive&             archive,
    const DirectoryEntry&      entry,
    const fs::path&            root,
    std::vector<std::uint8_t>& buffer) {
    const auto output = root / entry.path_;
#if defined(_WIN32) && !defined(__CYGWIN__)
    if (!IsNativeName(entry.info_.name_)) {
        return std::make_error_code(std::errc::invalid_argument);
    }
#endif

    // Every directory is created before its descendants. Exclusive creates also reject aliases
    // on case-insensitive or normalization-insensitive filesystems.
    if (entry.info_.is_directory_) {
        std::error_code error;
        if (!fs::create_directory(output, error)) {
            return error ? error : std::make_error_code(std::errc::file_exists);
        }
        return {};
    }
    const auto input = archive.OpenFile(entry.path_);
    if (!input) {
        return input.GetError();
    }
    auto target = XOS::Common::File::Open(
        output,
        {.access_      = XOS::Common::FileAccess::WRITE,
         .disposition_ = XOS::Common::FileDisposition::CREATE_EXCLUSIVE,
         .no_follow_   = true});
    if (!target) {
        return target.GetError();
    }

    // A raw mapping can be written directly. Compressed files stream in full logical blocks.
    auto& file = target.GetValue();
    if (const auto bytes = input.GetValue().BorrowBytes()) {
        const auto write = file.WriteBestEffort(*bytes);
        if (!write.IsComplete(bytes->size())) {
            return write.error_ ? write.error_ : std::make_error_code(std::errc::io_error);
        }
    } else {
        buffer.resize(Detail::kBlockSize);
        for (std::uint64_t offset = 0; offset < entry.info_.size_;) {
            const auto expected =
                std::min<std::uint64_t>(buffer.size(), entry.info_.size_ - offset);
            const auto read = input.GetValue().ReadAt(offset, buffer);
            if (!read || read.GetValue() != expected) {
                return read ? std::make_error_code(std::errc::io_error) : read.GetError();
            }
            const auto write = file.WriteBestEffort(std::span(buffer).first(read.GetValue()));
            if (!write.IsComplete(read.GetValue())) {
                return write.error_ ? write.error_ : std::make_error_code(std::errc::io_error);
            }
            offset += read.GetValue();
        }
    }
    if (const auto error = file.Flush()) {
        return error;
    }
    return file.Close();
}

/**
 * @brief Publish the completed tree without replacing a pre-existing destination.
 * @param staging Completed private directory beside the destination.
 * @param destination New path in a trusted directory.
 * @return Empty status or an exclusive creation or rename error.
 */
std::error_code Publish(const fs::path& staging, const fs::path& destination) {
#if defined(_WIN32) && !defined(__CYGWIN__)
    // MoveFileW refuses an existing destination, including an empty directory.
    if (!MoveFileW(staging.c_str(), destination.c_str())) {
        return {static_cast<int>(GetLastError()), std::system_category()};
    }
    return {};
#else
    // Reserve the name exclusively before rename, since POSIX rename can replace an empty dir.
    std::error_code error;
    if (!fs::create_directory(destination, error)) {
        return error ? error : std::make_error_code(std::errc::file_exists);
    }

    // Only the owned empty reservation is eligible for cleanup if publication fails.
    fs::rename(staging, destination, error);
    if (error) {
        std::error_code cleanup;
        fs::remove(destination, cleanup);
    }
    return error;
#endif
}

}  // namespace

/**
 * @brief Stage and publish the complete archive tree in a new directory.
 * @param archive Native archive file path.
 * @param destination Desired new directory in a trusted existing parent.
 * @return Success or an archive or filesystem error.
 */
Result<void> DumpArchive(const fs::path& archive, const fs::path& destination) {
    if (!XOS::Common::IsValidFilePath(destination) || destination.filename().empty() ||
        destination.filename() == "." || destination.filename() == "..") {
        return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    std::error_code error;
    const auto      parent =
        fs::canonical(destination.has_parent_path() ? destination.parent_path() : ".", error);
    if (error) {
        return Result<void>::Failure(error);
    }
    const auto output   = parent / destination.filename();
    const auto existing = fs::symlink_status(output, error);
    if (fs::exists(existing)) {
        return Result<void>::Failure(std::make_error_code(std::errc::file_exists));
    }
    if (error && error != std::errc::no_such_file_or_directory) {
        return Result<void>::Failure(error);
    }

    // Work only inside a private directory until all entry reads and writes have succeeded.
    const auto input = Archive::Open(archive);
    if (!input) {
        return Result<void>::Failure(input.GetError());
    }
    auto staging = XOS::Common::TemporaryDirectory::Create(parent);
    if (!staging) {
        return Result<void>::Failure(staging.GetError());
    }
    const auto&               root = staging.GetValue().Path();
    std::vector<std::uint8_t> buffer;
    error.clear();
    const auto walked = input.GetValue().Walk({}, [&](const DirectoryEntry& entry) {
        error = WriteEntry(input.GetValue(), entry, root, buffer);
        return !error;
    });
    if (!walked || error) {
        return Result<void>::Failure(walked ? error : walked.GetError());
    }
    if (const auto publish = Publish(root, output)) {
        return Result<void>::Failure(publish);
    }
    static_cast<void>(staging.GetValue().Release());
    return Result<void>::Success();
}

}  // namespace XOS::Rof
