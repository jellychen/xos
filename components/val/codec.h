/**
 * @file codec.h
 * @brief Provides the versioned Val binary codec and borrowed binary-frame access.
 */

#ifndef COMPONENTS_VAL_CODEC_H
#define COMPONENTS_VAL_CODEC_H

#include "value.h"

#include <array>
#include <memory>
#include <utility>

namespace XOS::Val {

/** @brief Status of a codec operation. */
enum class CodecError : std::uint8_t {
    /** @brief Operation completed. */
    NONE,
    /** @brief Input is not a complete, valid Val frame. */
    INVALID_FRAME,
    /** @brief Frame exceeds the supported size or depth. */
    LIMIT_EXCEEDED,
    /** @brief Destination cannot fit the complete frame. */
    OUTPUT_TOO_SMALL,
    /** @brief Storage for the operation could not be allocated. */
    OUT_OF_MEMORY,
    /**
     * @brief This target or build cannot preserve the V1 wire representation.
     */
    UNSUPPORTED,
};

/** @brief Owns the exact byte allocation of an encoded frame. */
class EncodedFrame final {
public:

    /**
     * @brief Borrow the initialized wire bytes.
     * @return View valid while the frame owns its storage.
     */
    [[nodiscard]] std::span<const std::uint8_t> Bytes() const& noexcept {
        return bytes_ ? std::span<const std::uint8_t>(bytes_.get(), size_)
                      : std::span<const std::uint8_t>{};
    }

    /** @brief Prevent borrowing from a temporary frame. */
    std::span<const std::uint8_t> Bytes() const&& = delete;

private:

    /** @brief Only successful serialization can construct an initialized frame. */
    friend std::optional<EncodedFrame> Serialize(const Value&, CodecError*) noexcept;

    /**
     * @brief Adopt an initialized wire allocation.
     * @param bytes Owned frame storage.
     * @param size Number of initialized frame bytes.
     */
    EncodedFrame(std::unique_ptr<std::uint8_t[]> bytes, std::size_t size) noexcept
        : bytes_(std::move(bytes)), size_(size) {
    }

    /** @brief Exact wire allocation. */
    std::unique_ptr<std::uint8_t[]> bytes_;
    /** @brief Number of bytes in the wire frame. */
    std::size_t size_;
};

/**
 * @brief A binary Val frame split into an owned header and a borrowed payload.
 */
struct BufferFrame {
    /** @brief Space for the version, type byte and longest wire length. */
    std::array<std::uint8_t, 15> header_{};
    /** @brief Number of initialized header bytes. */
    std::size_t header_size_ = 0;
    /** @brief Data bytes borrowed from the original Value. */
    std::span<const std::uint8_t> payload_;

    /**
     * @brief Access the first segment of the frame.
     * @return Header and wire length, followed on the wire by payload_.
     */
    [[nodiscard]] std::span<const std::uint8_t> Header() const& noexcept {
        return {header_.data(), header_size_};
    }

    /** @brief Prevent a view into a temporary frame. */
    std::span<const std::uint8_t> Header() const&& = delete;
};

/**
 * @brief Count the bytes in a complete binary frame, without allocating.
 * @param value Value to serialize.
 * @return Size in bytes, or no value if the size or nesting exceeds the codec limit.
 */
[[nodiscard]] std::optional<std::size_t> SerializedSize(const Value& value) noexcept;

/**
 * @brief Serialize into external writable storage.
 * @param value Value to serialize.
 * @param output Writable bytes that do not overlap with value's storage.
 * @param error Optional failure status output.
 * @return Bytes written, or no value on insufficient storage or an unsupported size or depth.
 *         The output remains untouched on failure.
 */
[[nodiscard]] std::optional<std::size_t> SerializeInto(
    const Value&            value,
    std::span<std::uint8_t> output,
    CodecError*             error = nullptr) noexcept;

/**
 * @brief Serialize into an independently owned frame.
 * @param value Value to serialize.
 * @param error Optional failure status output.
 * @return Complete frame or no value on size, depth or allocation failure.
 */
[[nodiscard]] std::optional<EncodedFrame> Serialize(
    const Value& value,
    CodecError*  error = nullptr) noexcept;

/**
 * @brief Validate and reconstruct an owned value from one complete frame.
 * @param input Entire wire frame, borrowed during the call.
 * @param error Optional failure status output.
 * @return Decoded value or no value on validation, limit or allocation failure.
 */
[[nodiscard]] std::optional<Value> Deserialize(
    std::span<const std::uint8_t> input,
    CodecError*                   error = nullptr) noexcept;

/**
 * @brief Decode a received frame and consume its byte vector on success.
 * @param input Owned wire frame. A top-level binary buffer can adopt its payload without copying.
 * @param error Optional failure status output.
 * @return Owned value, or no value without consuming input on failure.
 */
[[nodiscard]] std::optional<Value> DeserializeOwned(
    std::vector<std::uint8_t>&& input,
    CodecError*                 error = nullptr) noexcept;

/**
 * @brief Form the two segments of a top-level binary buffer frame without copying its data.
 * @param value Source buffer, which must remain alive and unchanged while the frame is used.
 * @return Segments in wire order, or no value when the source is another type.
 */
[[nodiscard]] std::optional<BufferFrame> SerializeBufferParts(const Value& value) noexcept;

/** @brief Prevent borrowing a buffer from a temporary value. */
std::optional<BufferFrame> SerializeBufferParts(const Value&& value) = delete;

/**
 * @brief Validate a top-level buffer frame and borrow its raw bytes without allocating.
 * @param input Complete wire frame, which must outlive the returned view.
 * @return Byte view, or no value on a malformed frame or a type mismatch.
 */
[[nodiscard]] std::optional<std::span<const std::uint8_t>> DeserializeBufferView(
    std::span<const std::uint8_t> input) noexcept;

}  // namespace XOS::Val

#endif  // COMPONENTS_VAL_CODEC_H
