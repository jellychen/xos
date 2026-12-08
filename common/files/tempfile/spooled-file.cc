/**
 * @file spooled-file.cc
 * @brief Implements binary temporary storage with transactional rollover.
 */

#include "spooled-file.h"
#include "../../numerics/checked-math.h"

#include <algorithm>
#include <new>

namespace XOS::Common::TempFile {
namespace {

using Bytes      = Result<std::size_t, std::error_code>;
using Offset     = Result<std::int64_t, std::error_code>;
using StagedFile = Result<NamedFile, std::error_code>;

/**
 * @brief Return the error used for reads or writes attempted after close.
 * @return Portable bad-file-descriptor error.
 */
std::error_code Closed() noexcept {
    return std::make_error_code(std::errc::bad_file_descriptor);
}

/**
 * @brief Report accepted bytes, including the prefix of a partially failed disk write.
 * @param file Open destination.
 * @param input Borrowed data to write at the current cursor.
 * @return Accepted byte count or the error if the cursor did not advance.
 */
Bytes WriteAcceptedPrefix(File& file, std::span<const std::uint8_t> input) noexcept {
    const auto transfer = file.WriteBestEffort(input);
    return transfer.error_ && transfer.bytes_ == 0 ? Bytes::Failure(transfer.error_)
                                                   : Bytes::Success(transfer.bytes_);
}

}  // namespace

/**
 * @brief Own deferred creation settings for a new empty spool.
 * @param maxSize Automatic spill threshold in bytes, or zero to disable.
 * @param options Borrowed settings copied once during construction.
 */
SpooledFile::SpooledFile(std::size_t maxSize, const NameOptions& options)
    : dir_(options.dir_), prefix_(options.prefix_), suffix_(options.suffix_), max_size_(maxSize) {
}

/**
 * @brief Move the active backing storage and invalidate the previous spool.
 * @param other Spool to consume.
 */
SpooledFile::SpooledFile(SpooledFile&& other) noexcept
    : dir_(std::move(other.dir_)),
      prefix_(std::move(other.prefix_)),
      suffix_(std::move(other.suffix_)),
      data_(std::move(other.data_)),
      disk_(std::move(other.disk_)),
      max_size_(other.max_size_),
      position_(other.position_),
      closed_(std::exchange(other.closed_, true)) {
}

/**
 * @brief Report whether operations use a native temporary file.
 * @return True when the spool has rolled over.
 */
bool SpooledFile::IsRolledOver() const noexcept {
    return disk_.has_value();
}

/**
 * @brief Read directly into caller storage from the current backing.
 * @param output Read destination.
 * @return Count or an error.
 */
Bytes SpooledFile::Read(std::span<std::uint8_t> output) {
    if (closed_) {
        return Bytes::Failure(Closed());
    }
    if (disk_) {
        return disk_->GetFile().Read(output);
    }
    if (output.empty() || std::cmp_greater_equal(position_, data_.size())) {
        return Bytes::Success(0);
    }
    const auto index = static_cast<std::size_t>(position_);
    const auto count = std::min(output.size(), data_.size() - index);
    std::copy_n(data_.data() + index, count, output.data());
    position_ += static_cast<std::int64_t>(count);
    return Bytes::Success(count);
}

/**
 * @brief Write into memory or stage a disk rollover and commit only after accepting data.
 * @param input Bytes borrowed for the write.
 * @return Number accepted or an error.
 */
Bytes SpooledFile::Write(std::span<const std::uint8_t> input) {
    if (closed_) {
        return Bytes::Failure(Closed());
    }
    if (input.empty()) {
        return Bytes::Success(0);
    }
    if (disk_) {
        return WriteAcceptedPrefix(disk_->GetFile(), input);
    }
    const auto count = CheckedCast<std::int64_t>(input.size());
    const auto end   = count ? CheckedAdd(position_, *count) : std::nullopt;
    if (!end) {
        return Bytes::Failure(std::make_error_code(std::errc::value_too_large));
    }
    if (max_size_ && std::cmp_greater(*end, max_size_)) {
        auto staged = StageDisk();
        if (!staged) {
            return Bytes::Failure(staged.GetError());
        }
        const auto written = WriteAcceptedPrefix(staged.GetValue().GetFile(), input);
        if (written) {
            CommitDisk(std::move(staged).GetValue());
        }
        return written;
    }
    if (std::cmp_greater(*end, data_.max_size())) {
        return Bytes::Failure(std::make_error_code(std::errc::value_too_large));
    }
    try {
        data_.resize(std::max(data_.size(), static_cast<std::size_t>(*end)));
    } catch (const std::bad_alloc&) {
        return Bytes::Failure(std::make_error_code(std::errc::not_enough_memory));
    }
    std::copy(input.begin(), input.end(), data_.data() + position_);
    position_ = *end;
    return Bytes::Success(input.size());
}

/**
 * @brief Change the logical cursor without allocating or extending memory.
 * @param origin Start, current position or end.
 * @param offset Signed displacement.
 * @return Position or an invalid-range error.
 */
Offset SpooledFile::Seek(File::Origin origin, std::int64_t offset) {
    if (closed_) {
        return Offset::Failure(Closed());
    }
    if (disk_) {
        return disk_->GetFile().Seek(origin, offset);
    }
    std::int64_t base = 0;
    switch (origin) {
    case File::Origin::BEGIN:   break;
    case File::Origin::CURRENT: base = position_; break;
    case File::Origin::END:     base = static_cast<std::int64_t>(data_.size()); break;
    default:                    return Offset::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const auto next = CheckedAdd(base, offset);
    if (!next || *next < 0) {
        return Offset::Failure(
            std::make_error_code(next ? std::errc::invalid_argument : std::errc::value_too_large));
    }
    position_ = *next;
    return Offset::Success(position_);
}

/**
 * @brief Read the length of the active backing storage.
 * @return Length or bad_file_descriptor when closed.
 */
Offset SpooledFile::GetLength() const noexcept {
    if (closed_) {
        return Offset::Failure(Closed());
    }
    return disk_ ? disk_->GetFile().GetLength() : Offset::Success(data_.size());
}

/**
 * @brief Resize the backing without changing the logical position.
 * @param length Requested byte extent.
 * @return Empty code or a size, allocation, or filesystem error.
 */
std::error_code SpooledFile::Truncate(std::int64_t length) {
    if (closed_) {
        return Closed();
    }
    if (length < 0) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    if (disk_) {
        return disk_->GetFile().SetLength(length);
    }
    if (max_size_ && std::cmp_greater(length, max_size_)) {
        auto staged = StageDisk();
        if (!staged) {
            return staged.GetError();
        }
        const auto error = staged.GetValue().GetFile().SetLength(length);
        if (!error) {
            CommitDisk(std::move(staged).GetValue());
        }
        return error;
    }
    if (std::cmp_greater(length, data_.max_size())) {
        return std::make_error_code(std::errc::value_too_large);
    }
    try {
        data_.resize(static_cast<std::size_t>(length));
    } catch (const std::bad_alloc&) {
        return std::make_error_code(std::errc::not_enough_memory);
    }
    return {};
}

/**
 * @brief Stage memory contents in a new native file before changing the active backing.
 * @return Empty code or the failed creation, transfer or seek error.
 */
std::error_code SpooledFile::Rollover() {
    if (closed_) {
        return Closed();
    }
    if (disk_) {
        return {};
    }
    auto staged = StageDisk();
    if (!staged) {
        return staged.GetError();
    }
    CommitDisk(std::move(staged).GetValue());
    return {};
}

/**
 * @brief Copy memory storage into a temporary file without publishing it yet.
 * @return File positioned at the current cursor, or the error that prevents rollover.
 */
StagedFile SpooledFile::StageDisk() {
    auto staged = TemporaryFile({dir_, prefix_, suffix_});
    if (!staged) {
        return staged;
    }
    auto&      file    = staged.GetValue().GetFile();
    const auto written = file.WriteBestEffort(data_);
    if (written.error_) {
        return StagedFile::Failure(written.error_);
    }
    const auto seek = file.Seek(File::Origin::BEGIN, position_);
    if (!seek) {
        return StagedFile::Failure(seek.GetError());
    }
    return staged;
}

/**
 * @brief Publish the staged disk file before releasing the memory buffer.
 * @param file Staged file containing the data and the current native cursor.
 */
void SpooledFile::CommitDisk(NamedFile&& file) noexcept {
    disk_.emplace(std::move(file));
    std::vector<std::uint8_t>().swap(data_);
}

/**
 * @brief Expose the native file, performing rollover on first access.
 * @return Borrowed native file or the rollout error.
 */
Result<File*, std::error_code> SpooledFile::GetFile() {
    using Handle     = Result<File*, std::error_code>;
    const auto error = Rollover();
    return error ? Handle::Failure(error) : Handle::Success(&disk_->GetFile());
}

/**
 * @brief Flush disk-backed data, if present.
 * @return Empty code or a filesystem error.
 */
std::error_code SpooledFile::Flush() noexcept {
    return closed_ ? Closed() : disk_ ? disk_->GetFile().Flush() : std::error_code{};
}

/**
 * @brief Make the spool unusable and release its backing.
 * @return Empty code or a filesystem cleanup error.
 */
std::error_code SpooledFile::Close() noexcept {
    closed_ = true;
    std::vector<std::uint8_t>().swap(data_);
    return disk_ ? disk_->Close() : std::error_code{};
}

}  // namespace XOS::Common::TempFile
