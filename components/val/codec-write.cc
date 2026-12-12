/**
 * @file codec-write.cc
 * @brief Measures and serializes versioned Val binary frames.
 */

#include "codec.h"

#include "wire-format.h"

#include <limits>
#include <new>
#include <string_view>

namespace XOS::Val {
namespace {

using Detail::WireTag;

/**
 * @brief Encode to storage or count bytes using the same traversal.
 * @tparam Write True to emit bytes after the frame has been sized.
 */
template <bool Write>
class Encoder final {
public:

    /**
     * @brief Start an encoder at the beginning of a frame.
     * @param output Writable storage for a sized frame, or nullptr while measuring.
     */
    explicit Encoder(std::uint8_t* output = nullptr) noexcept : output_(output) {
    }

    /**
     * @brief Count or write the frame header and recursively encode its value.
     * @param value Root value.
     * @return True when the frame is representable.
     */
    bool Frame(const Value& value) noexcept {
        return Bytes(Detail::kWireHeader.data(), Detail::kWireHeader.size()) && Node(value, 0);
    }

    /**
     * @brief Emit the prefix of a binary buffer frame.
     * @param value Top-level binary value.
     * @param length Number of bytes in the borrowed buffer.
     */
    void BufferHeader(const Value& value, std::size_t length) noexcept {
        Bytes(Detail::kWireHeader.data(), Detail::kWireHeader.size());
        Tag(value, WireTag::BUFFER);
        Length(length);
    }

    /**
     * @brief Read the current encoded byte count.
     * @return Number of emitted or measured bytes.
     */
    [[nodiscard]] std::size_t Size() const noexcept {
        return size_;
    }

private:

    /** @brief Destination of an already sized frame, unused while measuring. */
    std::uint8_t* output_;
    /** @brief Number of encoded or measured bytes. */
    std::size_t size_ = 0;

    /**
     * @brief Reserve room for the next field.
     * @param count Number of bytes.
     * @return True unless the measured length overflows.
     */
    bool Advance(std::size_t count) noexcept {
        if constexpr (!Write) {
            if (count > (std::numeric_limits<std::size_t>::max)() - size_) {
                return false;
            }
        }
        size_ += count;
        return true;
    }

    /**
     * @brief Emit or measure raw bytes.
     * @param data Input storage.
     * @param count Number of bytes to process.
     * @return True when the total length is representable.
     */
    bool Bytes(const void* data, std::size_t count) noexcept {
        if constexpr (Write) {
            if (count != 0) {
                std::memcpy(output_ + size_, data, count);
            }
        }
        return Advance(count);
    }

    /**
     * @brief Encode a tag with its read-only bit.
     * @param value Source of the read-only flag.
     * @param tag Stable wire tag.
     * @return True when the total length is representable.
     */
    bool Tag(const Value& value, WireTag tag) noexcept {
        const auto byte = static_cast<std::uint8_t>(
            static_cast<std::uint8_t>(tag) | (value.IsReadOnly() ? Detail::kWireReadOnly : 0));
        return Bytes(&byte, 1);
    }

    /**
     * @brief Encode a canonical unsigned base-128 length.
     * @param length Number of bytes or child values.
     * @return True when the total length is representable.
     */
    bool Length(std::size_t length) noexcept {
        while (length >= 128) {
            const auto byte = static_cast<std::uint8_t>((length & 127) | 128);
            if (!Bytes(&byte, 1)) {
                return false;
            }
            length >>= 7;
        }
        const auto byte = static_cast<std::uint8_t>(length);
        return Bytes(&byte, 1);
    }

    /**
     * @brief Emit a fixed-width scalar.
     * @param word Scalar representation.
     * @return True when the total length is representable.
     */
    bool Word(std::uint64_t word) noexcept {
        if constexpr (Write) {
            Detail::StoreWord(output_ + size_, word);
        }
        return Advance(sizeof(word));
    }

    /**
     * @brief Process a tagged value and its children.
     * @param value Current value.
     * @param depth Nesting edges from the root.
     * @return True on success, false on an unsupported size or depth.
     */
    bool Node(const Value& value, std::size_t depth) noexcept {
        if (depth > Detail::kWireDepth) {
            return false;
        }
        switch (value.GetType()) {
        case Type::NULL_VALUE: return Tag(value, WireTag::NULL_VALUE);
        case Type::BOOL:
            return Tag(value, *value.As<bool>() ? WireTag::TRUE_VALUE : WireTag::FALSE_VALUE);
        case Type::INT64:
            return Tag(value, WireTag::INT64) &&
                   Word(std::bit_cast<std::uint64_t>(*value.As<std::int64_t>()));
        case Type::UINT64: return Tag(value, WireTag::UINT64) && Word(*value.As<std::uint64_t>());
        case Type::DOUBLE:
            return Tag(value, WireTag::DOUBLE) &&
                   Word(Detail::WireNumberCast<std::uint64_t>(*value.As<double>()));
        case Type::STRING: {
            const auto text = *value.GetString();
            return Tag(value, WireTag::STRING) && Length(text.size()) &&
                   Bytes(text.data(), text.size());
        }
        case Type::BUFFER: {
            const auto bytes = *value.GetBuffer();
            return Tag(value, WireTag::BUFFER) && Length(bytes.size()) &&
                   Bytes(bytes.data(), bytes.size());
        }
        case Type::ARRAY: {
            const auto items = value.GetArray();
            if (!Tag(value, WireTag::ARRAY) || !Length(items.size())) {
                return false;
            }
            for (const auto& item : items) {
                if (!Node(item, depth + 1)) {
                    return false;
                }
            }
            return true;
        }
        case Type::OBJECT: {
            const auto members = value.GetMembers();
            if (!Tag(value, WireTag::OBJECT) || !Length(members.size())) {
                return false;
            }
            for (const auto& [key, item] : members) {
                if (!Length(key.size()) || !Bytes(key.data(), key.size()) ||
                    !Node(item, depth + 1)) {
                    return false;
                }
            }
            return true;
        }
        }
        return false;
    }
};

}  // namespace

/**
 * @brief Measure a binary frame without allocating.
 * @param value Source value.
 * @return Full encoded size or no value on size or depth failure.
 */
std::optional<std::size_t> SerializedSize(const Value& value) noexcept {
    if constexpr (!Detail::kWireSupported) {
        return std::nullopt;
    }
    Encoder<false> measure;
    return measure.Frame(value) ? std::optional(measure.Size()) : std::nullopt;
}

/**
 * @brief Write a binary frame only after validating its size.
 * @param value Source value.
 * @param output Destination bytes.
 * @param error Optional codec status output.
 * @return Number written or no value without touching output.
 */
std::optional<std::size_t>
SerializeInto(const Value& value, std::span<std::uint8_t> output, CodecError* error) noexcept {
    if constexpr (!Detail::kWireSupported) {
        Detail::SetCodecError(error, CodecError::UNSUPPORTED);
        return std::nullopt;
    }
    const auto size = SerializedSize(value);
    if (!size || *size > output.size()) {
        Detail::SetCodecError(
            error, size ? CodecError::OUTPUT_TOO_SMALL : CodecError::LIMIT_EXCEEDED);
        return std::nullopt;
    }
    Encoder<true> encoder(output.data());
    encoder.Frame(value);
    Detail::SetCodecError(error, CodecError::NONE);
    return size;
}

/**
 * @brief Allocate the exact encoded frame and fill it.
 * @param value Source value.
 * @param error Optional codec status output.
 * @return Owned frame or no value on size, depth or allocation failure.
 */
std::optional<EncodedFrame> Serialize(const Value& value, CodecError* error) noexcept {
    if constexpr (!Detail::kWireSupported) {
        Detail::SetCodecError(error, CodecError::UNSUPPORTED);
        return std::nullopt;
    }
    const auto size = SerializedSize(value);
    if (!size) {
        Detail::SetCodecError(error, CodecError::LIMIT_EXCEEDED);
        return std::nullopt;
    }
    // The encoder initializes the entire frame. Skip zero-filling before writing.
    std::unique_ptr<std::uint8_t[]> bytes(new (std::nothrow) std::uint8_t[*size]);
    if (!bytes) {
        Detail::SetCodecError(error, CodecError::OUT_OF_MEMORY);
        return std::nullopt;
    }
    Encoder<true> encoder(bytes.get());
    encoder.Frame(value);
    Detail::SetCodecError(error, CodecError::NONE);
    return EncodedFrame(std::move(bytes), *size);
}

/**
 * @brief Return header and payload as separate segments of the same wire frame.
 * @param value Top-level binary value supplying borrowed bytes.
 * @return Frame segments or no value on a type mismatch.
 */
std::optional<BufferFrame> SerializeBufferParts(const Value& value) noexcept {
    if constexpr (!Detail::kWireSupported) {
        return std::nullopt;
    }
    const auto bytes = value.GetBuffer();
    if (!bytes) {
        return std::nullopt;
    }
    BufferFrame   frame;
    Encoder<true> encoder(frame.header_.data());
    encoder.BufferHeader(value, bytes->size());
    frame.header_size_ = encoder.Size();
    frame.payload_     = *bytes;
    return frame;
}

}  // namespace XOS::Val
