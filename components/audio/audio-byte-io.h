/**
 * @file audio-byte-io.h
 * @brief Declares byte callbacks for application-owned audio storage.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_BYTE_IO_H
#define NXR_COMPONENTS_AUDIO_AUDIO_BYTE_IO_H

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>

namespace XOS {

/**
 * @brief Read up to the span length at an absolute byte offset.
 * @details Return the count copied or throw on failure. Zero is valid only at EOF. The span
 * is borrowed for the call and reads may be repeated or arrive out of order.
 */
using AudioReadBytes = std::function<std::size_t(std::uint64_t, std::span<std::byte>)>;

/**
 * @brief Write the entire borrowed span at an absolute byte offset or throw on failure.
 * @details Offsets can go backwards when the muxer updates a header. The caller owns the
 * destination and can discard partial output after a failure or when Finish is omitted.
 */
using AudioWriteBytes = std::function<void(std::uint64_t, std::span<const std::byte>)>;

}  // namespace XOS

#endif
