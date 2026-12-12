/**
 * @file file.cc
 * @brief Implements positioned reads for local and archived regular files.
 */

#include "file.h"
#include "entry.h"
#include "format.h"
#include "components/zlib/constants.h"
#include "components/zlib/error.h"
#include "components/zlib/streams.h"

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <utility>

namespace XOS::Rof {
namespace {

/**
 * @brief Copy a logical range by validating and decoding only the blocks it intersects.
 * @param entry Bounded mapped payload and logical file size.
 * @param offset First requested logical byte.
 * @param output Destination clamped to the logical file size.
 * @return Bytes copied or a corrupt-block or allocation error.
 * @throws std::bad_alloc If block decode storage cannot be allocated.
 */
Result<std::size_t>
ReadBlocks(const Detail::Entry& entry, std::uint64_t offset, std::span<std::uint8_t> output) {
    using namespace Detail;

    // Mount validation guarantees that the block table fits inside the payload.
    const auto  blockCount = CountBlocks(entry.size_);
    const auto  dataSize   = entry.payload_.size() - blockCount * sizeof(std::uint64_t);
    const auto* table      = entry.payload_.data() + dataSize;
    const auto  requested  = output.size();
    std::optional<Zlib::Streams::Inflate> decoder;

    // Decode only the blocks touched by the requested range.
    while (!output.empty()) {
        const auto block    = offset / kBlockSize;
        const auto skip     = static_cast<std::size_t>(offset % kBlockSize);
        const auto expected = static_cast<std::size_t>(
            std::min<std::uint64_t>(kBlockSize, entry.size_ - block * kBlockSize));
        const auto start =
            block == 0 ? 0 : Load<std::uint64_t>(table + (block - 1) * sizeof(std::uint64_t));
        const auto end = Load<std::uint64_t>(table + block * sizeof(std::uint64_t));
        if (end <= start || end > dataSize || end - start > expected ||
            (block + 1 == blockCount && end != dataSize)) {
            return Result<std::size_t>::Failure(BadArchive());
        }

        // A block matching its logical size is raw. Shorter blocks are complete zlib streams.
        const auto  stored = static_cast<std::size_t>(end - start);
        const auto  count  = std::min(output.size(), expected - skip);
        const auto* input  = entry.payload_.data() + start;
        if (stored == expected) {
            std::copy_n(input + skip, count, output.data());
        } else {
            try {
                if (decoder) {
                    decoder->Reset();
                } else {
                    Zlib::Options options;
                    options.chunk_size_               = kBlockSize;
                    options.reject_garbage_after_end_ = true;
                    decoder.emplace(options);
                }
                const auto decoded = decoder->End({input, stored}, expected);
                if (decoded.size() != expected) {
                    return Result<std::size_t>::Failure(BadArchive());
                }
                std::copy_n(decoded.data() + skip, count, output.data());
            } catch (const Zlib::Error& error) {
                if (error.Status() == Zlib::Constants::kZMemError) {
                    return Result<std::size_t>::Failure(
                        std::make_error_code(std::errc::not_enough_memory));
                }
                return Result<std::size_t>::Failure(BadArchive());
            } catch (const std::length_error&) {
                return Result<std::size_t>::Failure(BadArchive());
            } catch (const std::runtime_error&) {
                return Result<std::size_t>::Failure(BadArchive());
            }
        }
        offset += count;
        output = output.subspan(count);
    }
    return Result<std::size_t>::Success(requested);
}

}  // namespace

/**
 * @brief Adopt a shared reference to one mapped entry.
 * @param entry Aliasing owner of the archive data.
 * @param info Public metadata snapshot.
 */
File::File(std::shared_ptr<const Detail::Entry> entry, FileInfo info) noexcept
    : source_(std::move(entry)), info_(std::move(info)) {
}

/**
 * @brief Adopt a local file opened for reading.
 * @param file Open native file.
 * @param info Metadata captured when the file was opened.
 */
File::File(XOS::Common::File file, FileInfo info) noexcept
    : source_(std::move(file)), info_(std::move(info)) {
}

/**
 * @brief Get the open-time metadata snapshot.
 * @return File size and attributes.
 */
const FileInfo& File::GetInfo() const noexcept {
    return info_;
}

/**
 * @brief Read at a logical offset without changing any file cursor.
 * @param offset First byte to read.
 * @param output Borrowed writable destination.
 * @return Bytes copied, including zero at EOF, or a read or format error.
 * @throws std::bad_alloc If block decode storage cannot be allocated.
 */
Result<std::size_t> File::ReadAt(std::uint64_t offset, std::span<std::uint8_t> output) const {
    // Clamp to the opened length before converting offsets or touching mapped data.
    if (offset >= info_.size_ || output.empty()) {
        return Result<std::size_t>::Success(0);
    }
    output = output.first(std::min<std::uint64_t>(output.size(), info_.size_ - offset));
    if (const auto* file = std::get_if<XOS::Common::File>(&source_)) {
        const auto read = file->ReadAtBestEffort(static_cast<std::int64_t>(offset), output);
        if (read.error_) {
            return Result<std::size_t>::Failure(read.error_);
        }
        return Result<std::size_t>::Success(read.bytes_);
    }
    const auto& entry = std::get<std::shared_ptr<const Detail::Entry>>(source_);
    if (!entry) {
        return Result<std::size_t>::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    if (info_.is_compressed_) {
        return ReadBlocks(*entry, offset, output);
    }
    std::copy_n(entry->payload_.data() + offset, output.size(), output.data());
    return Result<std::size_t>::Success(output.size());
}

/**
 * @brief Read the entire opened length after enforcing the caller's allocation bound.
 * @param maxBytes Maximum permitted logical size in bytes.
 * @return Owned bytes or an I/O, format or size error.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
Result<std::vector<std::uint8_t>> File::ReadAll(std::size_t maxBytes) const {
    std::vector<std::uint8_t> bytes;
    if (info_.size_ > maxBytes || info_.size_ > bytes.max_size()) {
        return Result<std::vector<std::uint8_t>>::Failure(
            std::make_error_code(std::errc::file_too_large));
    }
    // Copy a contiguous mapping directly without first initializing the destination.
    if (const auto view = BorrowBytes()) {
        bytes.assign(view->begin(), view->end());
        return Result<std::vector<std::uint8_t>>::Success(std::move(bytes));
    }

    // Reserve the final storage once. A short read indicates the local file shrank.
    bytes.resize(static_cast<std::size_t>(info_.size_));
    const auto read = ReadAt(0, bytes);
    if (!read) {
        return Result<std::vector<std::uint8_t>>::Failure(read.GetError());
    }
    if (read.GetValue() != bytes.size()) {
        return Result<std::vector<std::uint8_t>>::Failure(
            std::make_error_code(std::errc::io_error));
    }
    return Result<std::vector<std::uint8_t>>::Success(std::move(bytes));
}

/**
 * @brief Obtain a zero-copy view of a contiguous raw archive entry.
 * @return Borrowed bytes tied to this handle or an empty optional.
 */
std::optional<std::span<const std::uint8_t>> File::BorrowBytes() const noexcept {
    const auto* entry = std::get_if<std::shared_ptr<const Detail::Entry>>(&source_);
    if (entry && *entry && !info_.is_compressed_) {
        return (*entry)->payload_;
    }
    return std::nullopt;
}

}  // namespace XOS::Rof
