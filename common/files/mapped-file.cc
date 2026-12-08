/**
 * @file mapped-file.cc
 * @brief Validates file mapping bounds and owns the resulting native view.
 */

#include "mapped-file.h"
#include "mapped-file-native.h"
#include "../numerics/checked-math.h"
#include "../thread/scoped-blocking-call.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace XOS::Common {
namespace {

/**
 * @brief Successful owned mapping or a filesystem error.
 */
using MappingResult = Result<MappedFile, std::error_code>;

/**
 * @brief Largest exposed or native range safely addressable by a pointer difference.
 */
constexpr auto kMaxView = static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max());

/**
 * @brief Check whether a mapping writes to the backing file.
 * @param access Mapping protection policy.
 * @return True for a shared writable mapping.
 */
bool IsSharedWrite(MappedFile::Access access) noexcept {
    return access == MappedFile::Access::READ_WRITE ||
           access == MappedFile::Access::READ_WRITE_EXTEND;
}

/**
 * @brief Check whether the protection value represents a supported mapping mode.
 * @param access Mapping protection policy.
 * @return True for a known mode.
 */
bool IsValidAccess(MappedFile::Access access) noexcept {
    return access == MappedFile::Access::READ_ONLY ||
           access == MappedFile::Access::READ_CODE_IMAGE ||
           access == MappedFile::Access::READ_WRITE_COPY || IsSharedWrite(access);
}

}  // namespace

/**
 * @brief Adopt a mapped view and the remaining ownership of its backing file.
 * @param file Open backing file.
 * @param address Aligned native view or nullptr.
 * @param displacement Prefix in bytes before the requested region.
 * @param size Requested number of bytes.
 * @param access Mapping protection policy.
 */
MappedFile::MappedFile(
    File        file,
    void*       address,
    std::size_t displacement,
    std::size_t size,
    Access      access) noexcept
    : file_(std::move(file)),
      address_(address),
      displacement_(displacement),
      size_(size),
      access_(access) {
}

/**
 * @brief Transfer ownership of the backing file and view.
 * @param other Mapping to move from.
 */
MappedFile::MappedFile(MappedFile&& other) noexcept
    : file_(std::move(other.file_)),
      address_(std::exchange(other.address_, nullptr)),
      displacement_(std::exchange(other.displacement_, 0)),
      size_(std::exchange(other.size_, 0)),
      access_(std::exchange(other.access_, Access::READ_ONLY)) {
}

/**
 * @brief Release the previous view and replace it with the source mapping.
 * @param other Mapping to move from.
 * @return This instance.
 */
MappedFile& MappedFile::operator=(MappedFile&& other) noexcept {
    if (this != &other) {
        Reset();
        file_         = std::move(other.file_);
        address_      = std::exchange(other.address_, nullptr);
        displacement_ = std::exchange(other.displacement_, 0);
        size_         = std::exchange(other.size_, 0);
        access_       = std::exchange(other.access_, Access::READ_ONLY);
    }
    return *this;
}

/**
 * @brief Unmap the view before releasing the backing file.
 */
MappedFile::~MappedFile() {
    Reset();
}

/**
 * @brief Release the entire native range, including any prefix hidden from the caller.
 */
void MappedFile::Reset() noexcept {
    if (address_) {
        const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
        Detail::UnmapNativeFile(address_, displacement_ + size_);
    }
    address_      = nullptr;
    displacement_ = 0;
    size_         = 0;
}

/**
 * @brief Borrow the requested mapped bytes.
 * @return Read-only bytes, or an empty span for an empty or moved-from owner.
 */
std::span<const std::uint8_t> MappedFile::Bytes() const noexcept {
    if (address_) {
        return {static_cast<const std::uint8_t*>(address_) + displacement_, size_};
    }
    return {};
}

/**
 * @brief Borrow mutable access when the native view allows writes.
 * @return Writable bytes or an empty span.
 */
std::span<std::uint8_t> MappedFile::WritableBytes() noexcept {
    if (address_ && (IsSharedWrite(access_) || access_ == Access::READ_WRITE_COPY)) {
        return {static_cast<std::uint8_t*>(address_) + displacement_, size_};
    }
    return {};
}

/**
 * @brief Synchronize dirty pages and then the backing file's data and metadata.
 * @return Empty status for a shared view, or a filesystem error.
 */
std::error_code MappedFile::Flush() const noexcept {
    if (!IsSharedWrite(access_)) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    if (!address_) {
        return {};
    }
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    if (const auto status = Detail::FlushNativeFileView(address_, size_ + displacement_)) {
        return status;
    }
    return file_.Flush();
}

/**
 * @brief Preserve the bounded read-only path opening entry point.
 * @param path Regular file path.
 * @param maxBytes Maximum length of the view.
 * @return Owned mapping or an error.
 */
MappingResult MappedFile::Open(const std::filesystem::path& path, std::size_t maxBytes) {
    return Open(path, maxBytes, Access::READ_ONLY);
}

/**
 * @brief Open a regular file with protections appropriate for the requested view.
 * @param path Regular file path.
 * @param maxBytes Maximum length of the view.
 * @param access Protection and persistence policy.
 * @return Owned mapping or an error.
 */
MappingResult
MappedFile::Open(const std::filesystem::path& path, std::size_t maxBytes, Access access) {
    if (!IsValidAccess(access) || access == Access::READ_WRITE_EXTEND) {
        return MappingResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
#ifndef _WIN32
    if (access == Access::READ_CODE_IMAGE) {
        return MappingResult::Failure(std::make_error_code(std::errc::operation_not_supported));
    }
#endif
    const auto openAccess = IsSharedWrite(access) ? FileAccess::READ_WRITE : FileAccess::READ;
    const bool shareWrite = access != Access::READ_ONLY && access != Access::READ_CODE_IMAGE;
    auto       opened     = File::OpenWithSharing(path, {openAccess}, shareWrite);
    if (!opened) {
        return MappingResult::Failure(opened.GetError());
    }
    auto mapping = Map(std::move(opened).GetValue(), maxBytes, access);
    if (mapping && access == Access::READ_ONLY) {
        // The original read-only overload closed its temporary file handle after mapping.
        static_cast<void>(mapping.GetValue().file_.Close());
    }
    return mapping;
}

/**
 * @brief Map an entire already-open file.
 * @param file File to consume.
 * @param maxBytes Maximum length of the view.
 * @param access Protection and persistence policy.
 * @return Owned mapping or an error.
 */
MappingResult MappedFile::Map(File file, std::size_t maxBytes, Access access) noexcept {
    return MapImpl(std::move(file), std::nullopt, maxBytes, access);
}

/**
 * @brief Map a range of an already-open file.
 * @param file File to consume.
 * @param region Byte offset and requested length.
 * @param access Protection and persistence policy.
 * @return Owned mapping or an error.
 */
MappingResult MappedFile::Map(File file, Region region, Access access) noexcept {
    return MapImpl(std::move(file), region, kMaxView, access);
}

/**
 * @brief Align the native view without exposing additional bytes or overflowing offsets.
 * @param file File to consume.
 * @param requested Byte offset and length, or empty to map the entire file.
 * @param maxBytes Maximum length of the view.
 * @param access Protection and persistence policy.
 * @return Owned mapping or a range or native error.
 */
MappingResult MappedFile::MapImpl(
    File                  file,
    std::optional<Region> requested,
    std::size_t           maxBytes,
    Access                access) noexcept {
    const bool extend    = access == Access::READ_WRITE_EXTEND;
    const bool codeImage = access == Access::READ_CODE_IMAGE;
    if (!IsValidAccess(access) || (extend && !requested) ||
        (requested && (requested->offset_ < 0 || codeImage))) {
        return MappingResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    if (!file || (file.access_ != FileAccess::READ_WRITE &&
                  (IsSharedWrite(access) || file.access_ != FileAccess::READ))) {
        return MappingResult::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    if (codeImage) {
        const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
        const auto image = Detail::MapNativeCodeImage(file, std::min(kMaxView, maxBytes));
        if (!image) {
            return MappingResult::Failure(image.GetError());
        }
        return MappingResult::Success(MappedFile(
            std::move(file), image.GetValue().address_, 0, image.GetValue().size_, access));
    }
    const auto length = file.GetLength();
    if (!length) {
        return MappingResult::Failure(length.GetError());
    }
    Region region{};
    if (requested) {
        region = *requested;
    } else {
        const auto converted = CheckedCast<std::size_t>(length.GetValue());
        if (!converted) {
            return MappingResult::Failure(std::make_error_code(std::errc::file_too_large));
        }
        region.size_ = *converted;
    }
    if (region.size_ > maxBytes || region.size_ > kMaxView) {
        return MappingResult::Failure(std::make_error_code(std::errc::file_too_large));
    }
    const auto end = CheckedAdd(region.offset_, static_cast<std::int64_t>(region.size_));
    if (!end) {
        return MappingResult::Failure(std::make_error_code(std::errc::value_too_large));
    }
    if (*end > length.GetValue() && (!extend || region.size_ == 0)) {
        return MappingResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    if (region.size_ == 0) {
        return MappingResult::Success(MappedFile(std::move(file), nullptr, 0, 0, access));
    }

    const auto granularity = Detail::FileMappingAlignment();
    if (granularity == 0) {
        return MappingResult::Failure(std::make_error_code(std::errc::operation_not_supported));
    }
    const auto displacement =
        static_cast<std::size_t>(region.offset_ % static_cast<std::int64_t>(granularity));
    if (displacement > kMaxView - region.size_) {
        return MappingResult::Failure(std::make_error_code(std::errc::file_too_large));
    }

    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    if (extend) {
        const auto allocation =
            Detail::AllocateFileView(file, region.offset_, *end, length.GetValue());
        if (allocation) {
            return MappingResult::Failure(allocation);
        }
    }
    const auto address = Detail::MapNativeFile(
        file.GetNativeHandle(),
        region.offset_ - static_cast<std::int64_t>(displacement),
        displacement + region.size_,
        access);
    if (!address) {
        return MappingResult::Failure(address.GetError());
    }
    return MappingResult::Success(
        MappedFile(std::move(file), address.GetValue(), displacement, region.size_, access));
}

}  // namespace XOS::Common
