/**
 * @file pack.cc
 * @brief Streams a directory tree into a ROF container before atomic publication.
 */

#include "pack.h"
#include "format.h"
#include "path.h"
#include "common/files/atomic-file-writer.h"
#include "common/files/enumerator.h"
#include "common/files/util.h"
#include "components/zlib/constants.h"
#include "components/zlib/error.h"
#include "components/zlib/streams.h"

#include <algorithm>
#include <array>
#include <bit>
#include <limits>
#include <optional>
#include <vector>

namespace XOS::Rof {
namespace {

/**
 * @brief Configure the shared encoder for independent, fast archive blocks.
 * @return Compression settings for a zlib-wrapped stream.
 */
Zlib::Options EncoderOptions() {
    Zlib::Options options;
    options.level_      = Zlib::Constants::kZBestSpeed;
    options.chunk_size_ = Detail::kBlockSize;
    return options;
}

/**
 * @brief Translate a compression failure to a packer status.
 * @param error Error from the shared zlib module.
 * @return Memory exhaustion or an encoding failure.
 */
std::error_code EncodeError(const Zlib::Error& error) noexcept {
    return std::make_error_code(
        error.Status() == Zlib::Constants::kZMemError ? std::errc::not_enough_memory
                                                      : std::errc::io_error);
}

/**
 * @brief Write file contents using reusable buffers and optional independent zlib streams.
 * @param file Open source file at its first byte.
 * @param size Logical file length in bytes.
 * @param writer Staging archive positioned at the next payload.
 * @param raw Reusable uncompressed block buffer.
 * @param stream Initialized compressor or nullptr for raw storage.
 * @param record Writable index prefix receiving the storage kind and byte count.
 * @return Empty status or an I/O or compression error.
 * @throws std::bad_alloc If the codec or block offset table cannot be allocated.
 */
std::error_code WriteContents(
    XOS::Common::File&             file,
    std::uint64_t                  size,
    XOS::Common::AtomicFileWriter& writer,
    std::span<std::uint8_t>        raw,
    Zlib::Streams::Deflate*        stream,
    std::uint8_t*                  record) {
    using namespace Detail;

    // Offsets describe each block end, even for raw blocks in otherwise compressed files.
    std::vector<std::uint8_t> table;
    std::uint64_t             stored             = 0;
    bool                      hasCompressedBlock = false;
    for (std::uint64_t remaining = size; remaining != 0;) {
        const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(remaining, raw.size()));
        const auto input = raw.first(count);
        const auto read  = file.ReadBestEffort(input);
        if (!read.IsComplete(count)) {
            return read.error_ ? read.error_ : std::make_error_code(std::errc::io_error);
        }
        std::span<const std::uint8_t> block = input;
        Zlib::Buffer                  compressed;

        // Reset the stream at each block boundary. Renew it before its accounting can overflow.
        if (stream) {
            try {
                if (stream->BytesWritten() > std::numeric_limits<std::size_t>::max() - count) {
                    *stream = Zlib::Streams::Deflate(EncoderOptions());
                } else {
                    stream->Reset();
                }
                compressed = stream->End(input);
            } catch (const Zlib::Error& error) {
                return EncodeError(error);
            }
            if (compressed.size() < block.size()) {
                block              = compressed;
                hasCompressedBlock = true;
            }
            const auto end = table.size();
            table.resize(end + sizeof(std::uint64_t));
            Store(table.data() + end, stored + block.size());
        }
        if (const auto error = writer.Write(block)) {
            return error;
        }
        stored += block.size();
        remaining -= count;
    }

    // Raw-only files remain contiguous and can be borrowed directly from the mapping.
    if (hasCompressedBlock) {
        if (const auto error = writer.Write(table)) {
            return error;
        }
        stored += table.size();
    }
    const auto kind = hasCompressedBlock ? StorageKind::BLOCKS : StorageKind::RAW;
    Store(record + 4, static_cast<std::uint32_t>(kind));
    Store(record + 16, stored);
    return {};
}

}  // namespace

/**
 * @brief Pack regular files and directories, then replace the final path atomically.
 * @param source Input directory whose children become the archive root.
 * @param destination Output path outside the source tree.
 * @param compression Requested compression policy.
 * @return Success or an input, filesystem or compression error.
 * @throws std::bad_alloc If staging or index storage cannot be allocated.
 * @throws std::filesystem::filesystem_error If a path cannot be converted to UTF-8.
 */
Result<void> PackDirectory(
    const std::filesystem::path& source,
    const std::filesystem::path& destination,
    Compression                  compression) {
    using namespace Detail;
    namespace fs = std::filesystem;

    // Keep the private staging directory and the previous output out of the input tree.
    if (!XOS::Common::IsValidFilePath(source) || !XOS::Common::IsValidFilePath(destination) ||
        destination.filename().empty() || destination.filename() == "." ||
        destination.filename() == ".." ||
        (compression != Compression::NONE && compression != Compression::ZLIB)) {
        return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
#if defined(_WIN32) && !defined(__CYGWIN__)
    if (!IsNativeName(Utf8Bytes(destination.filename().u8string()))) {
        return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
#endif
    std::error_code error;
    const auto      root = fs::canonical(source, error);
    if (error) {
        return Result<void>::Failure(error);
    }
    const auto parent =
        fs::canonical(destination.has_parent_path() ? destination.parent_path() : ".", error);
    if (error) {
        return Result<void>::Failure(error);
    }
    if (ContainsPath(root, parent)) {
        return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    auto listing = XOS::Common::FileEnumerator::Open(
        root,
        {.pattern_   = {},
         .recursive_ = true,
         .max_depth_ = std::numeric_limits<std::size_t>::max()});
    if (!listing) {
        return Result<void>::Failure(listing.GetError());
    }
    auto staging = XOS::Common::AtomicFileWriter::Open(parent / destination.filename());
    if (!staging) {
        return Result<void>::Failure(staging.GetError());
    }
    auto& writer = staging.GetValue();
    if (const auto writeError = writer.Write(kMagic)) {
        return Result<void>::Failure(writeError);
    }

    // The shared codec retains its state and output scratch across independent blocks.
    std::optional<Zlib::Streams::Deflate> stream;
    if (compression == Compression::ZLIB) {
        try {
            stream.emplace(EncoderOptions());
        } catch (const Zlib::Error& error) {
            return Result<void>::Failure(EncodeError(error));
        }
    }
    std::vector<std::uint8_t> raw(kBlockSize);
    std::vector<std::uint8_t> index;
    std::uint64_t             indexOffset = kMagic.size();
    std::uint64_t             entryCount  = 0;

    // The enumerator yields one entry at a time. Only names and fixed metadata stay in memory.
    for (;;) {
        const auto next = listing.GetValue().Next();
        if (!next) {
            return Result<void>::Failure(next.GetError());
        }
        if (!next.GetValue()) {
            break;
        }
        const auto& entry = *next.GetValue();
        const auto  path  = entry.path_.lexically_relative(root).generic_u8string();
        if (path.size() > std::numeric_limits<std::uint32_t>::max() ||
            !IsRelativePath(Utf8Bytes(path))) {
            return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
        }
        const auto cursor = index.size();
        index.resize(cursor + kRecordSize);
        auto* record = index.data() + cursor;
        Store(record, static_cast<std::uint32_t>(path.size()));
        const auto modified =
            entry.modified_ ? entry.modified_->time_since_epoch().count() : kNoTime;
        Store(record + 24, std::bit_cast<std::uint64_t>(static_cast<std::int64_t>(modified)));

        // Preserve empty folders and reject source entries with no regular ROF representation.
        if (entry.type_ == XOS::Common::FileEntryType::DIRECTORY) {
            Store(record + 4, static_cast<std::uint32_t>(StorageKind::DIRECTORY));
        } else if (entry.type_ == XOS::Common::FileEntryType::FILE) {
            auto file = XOS::Common::File::Open(entry.path_, {.no_follow_ = true});
            if (!file) {
                return Result<void>::Failure(file.GetError());
            }
            const auto length = file.GetValue().GetLength();
            if (!length) {
                return Result<void>::Failure(length.GetError());
            }
            const auto size = static_cast<std::uint64_t>(length.GetValue());
            Store(record + 8, size);
            error = WriteContents(
                file.GetValue(), size, writer, raw, stream ? &*stream : nullptr, record);
            if (error) {
                return Result<void>::Failure(error);
            }
            indexOffset += Load<std::uint64_t>(record + 16);
        } else {
            return Result<void>::Failure(std::make_error_code(std::errc::operation_not_supported));
        }
        index.insert(index.end(), path.begin(), path.end());
        ++entryCount;
    }

    // Publish only once the complete payload, index and footer have been written and flushed.
    std::array<std::uint8_t, kFooterSize> footer{};
    Store(footer.data(), indexOffset);
    Store(footer.data() + 8, entryCount);
    if ((error = writer.Write(index)) || (error = writer.Write(footer)) ||
        (error = writer.Flush()) || (error = writer.Publish())) {
        return Result<void>::Failure(error);
    }
    return Result<void>::Success();
}

}  // namespace XOS::Rof
