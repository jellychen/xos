/**
 * @file codec.cc
 * @brief Implements common flush validation and optional codec operations.
 */

#include "codec.h"

#include "system-support.h"

#include <stdexcept>

namespace XOS::Zlib::Detail {

/**
 * @brief Check format switches for stream creation and worker submission.
 * @param mode Wire format and direction.
 * @return Whether the required wire format is available.
 */
bool IsModeSupported(Mode mode) noexcept {
    switch (mode) {
    case Mode::DEFLATE:
    case Mode::INFLATE: return GetFormatSupport(Format::ZLIB) == SystemSupport::SUPPORTED;
    case Mode::GZIP:
    case Mode::GUNZIP:  return GetFormatSupport(Format::GZIP) == SystemSupport::SUPPORTED;
    case Mode::DEFLATE_RAW:
    case Mode::INFLATE_RAW:
        return GetFormatSupport(Format::DEFLATE_RAW) == SystemSupport::SUPPORTED;
    case Mode::UNZIP:
        return GetFormatSupport(Format::GZIP) == SystemSupport::SUPPORTED ||
               GetFormatSupport(Format::ZLIB) == SystemSupport::SUPPORTED;
    case Mode::BROTLI_COMPRESS:
    case Mode::BROTLI_DECOMPRESS:
        return GetFormatSupport(Format::BROTLI) == SystemSupport::SUPPORTED;
    case Mode::ZSTD_COMPRESS:
    case Mode::ZSTD_DECOMPRESS: return GetFormatSupport(Format::ZSTD) == SystemSupport::SUPPORTED;
    }
    return false;
}

/**
 * @brief Record the flush operation values for a codec family.
 * @param process Default Write operation.
 * @param finish Default End operation.
 * @param flush Default Flush operation.
 * @param maxFlush Highest supported operation.
 */
Codec::Codec(int process, int finish, int flush, int maxFlush) noexcept
    : process_(process), finish_(finish), flush_(flush), max_flush_(maxFlush) {
}

/**
 * @brief Leave a single-member codec stopped at the end of its first member.
 * @param input Remaining input, unused for single-member codecs.
 * @return False because this codec does not accept another member.
 */
bool Codec::StartNextMember([[maybe_unused]] Bytes input) {
    return false;
}

/**
 * @brief Check the native operation range.
 * @param kind Proposed flush operation.
 * @throws std::invalid_argument If the operation is outside this codec family's range.
 */
void Codec::ValidateFlush(int kind) const {
    if (kind < process_ || kind > max_flush_) {
        throw std::invalid_argument("invalid codec flush operation");
    }
}

/**
 * @brief Determine whether an operation requires a complete member.
 * @param kind Validated native flush operation.
 * @return True for the native finish operation.
 */
bool Codec::RequiresEnd(int kind) const {
    return kind == finish_;
}

/**
 * @brief Reject dynamic parameter changes on codecs without this operation.
 * @param level Proposed zlib level, unused by this codec.
 * @param strategy Proposed zlib strategy, unused by this codec.
 * @param output Output slab left untouched.
 * @throws std::logic_error Always.
 */
std::size_t Codec::SetParams(
    [[maybe_unused]] int                     level,
    [[maybe_unused]] int                     strategy,
    [[maybe_unused]] std::span<std::uint8_t> output) {
    throw std::logic_error("Params is only available on deflate encoders");
}

/**
 * @brief Reject dynamic parameter changes on codecs without this operation.
 * @param level Proposed zlib level, unused by this codec.
 * @param strategy Proposed zlib strategy, unused by this codec.
 * @throws std::logic_error Always.
 */
bool Codec::NeedsParams([[maybe_unused]] int level, [[maybe_unused]] int strategy) const {
    throw std::logic_error("Params is only available on deflate encoders");
}

}  // namespace XOS::Zlib::Detail
