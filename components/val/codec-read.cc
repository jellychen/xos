/**
 * @file codec-read.cc
 * @brief Validates wire frames and decodes owned values or borrowed buffer data.
 */

#include "codec.h"

#include "payload.h"
#include "wire-format.h"

#include <cmath>
#include <limits>
#include <memory>
#include <new>
#include <string_view>
#include <utility>

namespace XOS::Val::Detail {

/** @brief Largest object supported by Val's packed index. */
constexpr std::size_t kMaxObjectMembers = std::size_t{1} << 30;

/**
 * @brief Reads a complete frame while bounding every advance by the remaining input.
 */
class Decoder final {
public:

    /**
     * @brief Start a decoder at the beginning of a frame.
     * @param input Bytes borrowed during decoding.
     */
    explicit Decoder(std::span<const std::uint8_t> input) noexcept : remaining_(input) {
    }

    /**
     * @brief Validate the version and read a complete owned value.
     * @return Value or no value on malformed input, including trailing bytes.
     */
    [[nodiscard]] std::optional<Value> Frame() noexcept {
        if (!Header()) {
            return std::nullopt;
        }
        auto result = Node(0);
        return remaining_.empty() ? std::move(result) : std::nullopt;
    }

    /**
     * @brief Validate a complete top-level buffer and borrow its payload.
     * @return Byte view on success, or no value on mismatch or malformed input.
     */
    [[nodiscard]] std::optional<std::span<const std::uint8_t>> BufferView() noexcept {
        if (!Header() || remaining_.empty() || Tag(remaining_.front()) != WireTag::BUFFER) {
            return std::nullopt;
        }
        remaining_      = remaining_.subspan(1);
        const auto size = Length();
        if (!size || *size != remaining_.size()) {
            return std::nullopt;
        }
        return remaining_;
    }

    /** @brief Report the reason for an unsuccessful decode. */
    [[nodiscard]] CodecError Error() const noexcept {
        return error_;
    }

    /**
     * @brief Decode one frame and adopt a long root buffer after reserving its ownership header.
     * @param input Original vector, changed only after decoding succeeds.
     * @return Owned value or a failure.
     */
    [[nodiscard]] std::optional<Value> OwnedFrame(std::vector<std::uint8_t>& input) noexcept {
        constexpr auto tagOffset = kWireHeader.size();
        if (input.size() <= tagOffset || Tag(input[tagOffset]) != WireTag::BUFFER) {
            auto value = Frame();
            if (value) {
                input.clear();
            }
            return value;
        }
        const auto bytes = BufferView();
        if (!bytes) {
            return std::nullopt;
        }
        const bool readOnly = (input[tagOffset] & kWireReadOnly) != 0;
        if (bytes->size() <= sizeof(Value::Storage::bytes_)) {
            auto value = Value::Buffer(*bytes);
            value.SetReadOnly(readOnly);
            input.clear();
            return value;
        }
        auto* payload = Payload::TryAllocate(Type::BUFFER, sizeof(BufferOwner));
        if (!payload) {
            return FailFrame(CodecError::OUT_OF_MEMORY);
        }
        const auto offset = input.size() - bytes->size();
        payload->size_    = bytes->size();
        ::new (static_cast<void*>(payload->Data<BufferOwner>()))
            BufferOwner{std::move(input), offset};
        input.clear();
        payload->has_owned_buffer_ = true;
        Value value(Type::BUFFER, payload);
        value.SetReadOnly(readOnly);
        return value;
    }

private:

    /** @brief Bytes that have not yet been consumed. */
    std::span<const std::uint8_t> remaining_;
    /** @brief First reported resource or format error. */
    CodecError error_ = CodecError::INVALID_FRAME;

    /** @brief Record a decoder failure and return an empty result. */
    [[nodiscard]] std::nullopt_t FailFrame(CodecError error) noexcept {
        error_ = error;
        return std::nullopt;
    }

    /**
     * @brief Strip the per-value read-only flag from a type tag.
     * @param byte Encoded type byte.
     * @return Tag value, possibly unknown.
     */
    [[nodiscard]] static WireTag Tag(std::uint8_t byte) noexcept {
        return static_cast<WireTag>(byte & ~kWireReadOnly);
    }

    /**
     * @brief Validate and consume the frame prefix.
     * @return True for the supported magic and version.
     */
    bool Header() noexcept {
        if (remaining_.size() < kWireHeader.size() ||
            std::memcmp(remaining_.data(), kWireHeader.data(), kWireHeader.size()) != 0) {
            return false;
        }
        remaining_ = remaining_.subspan(kWireHeader.size());
        return true;
    }

    /**
     * @brief Read a canonical length and check it fits the host's address space.
     * @return Length or no value on overflow, overlong encoding or truncation.
     */
    [[nodiscard]] std::optional<std::size_t> Length() noexcept {
        std::uint64_t length = 0;
        for (unsigned shift = 0; shift < 64; shift += 7) {
            if (remaining_.empty()) {
                return std::nullopt;
            }
            const auto byte  = remaining_.front();
            remaining_       = remaining_.subspan(1);
            const auto chunk = std::uint64_t(byte & 127);
            if (shift == 63 && chunk > 1) {
                return std::nullopt;
            }
            length |= chunk << shift;
            if ((byte & 128) == 0) {
                if (shift != 0 && chunk == 0) {
                    return std::nullopt;
                }
                if (length > (std::numeric_limits<std::size_t>::max)()) {
                    error_ = CodecError::LIMIT_EXCEEDED;
                    return std::nullopt;
                }
                return static_cast<std::size_t>(length);
            }
        }
        return std::nullopt;
    }

    /**
     * @brief Read a length-prefixed byte range.
     * @return Borrowed range, or no value on a bad length or truncation.
     */
    [[nodiscard]] std::optional<std::span<const std::uint8_t>> Bytes() noexcept {
        const auto size = Length();
        if (!size || *size > remaining_.size()) {
            return std::nullopt;
        }
        const auto result = remaining_.first(*size);
        remaining_        = remaining_.subspan(*size);
        return result;
    }

    /**
     * @brief Read eight little-endian scalar bytes.
     * @return Word or no value when truncated.
     */
    [[nodiscard]] std::optional<std::uint64_t> Word() noexcept {
        if (remaining_.size() < sizeof(std::uint64_t)) {
            return std::nullopt;
        }
        const auto result = LoadWord(remaining_.data());
        remaining_        = remaining_.subspan(sizeof(std::uint64_t));
        return result;
    }

    /**
     * @brief Read a tagged node, including the stored read-only state.
     * @param depth Number of nesting edges from the root.
     * @return Decoded node or no value on invalid input.
     */
    [[nodiscard]] std::optional<Value> Node(std::size_t depth) noexcept {
        if (depth > kWireDepth) {
            return FailFrame(CodecError::LIMIT_EXCEEDED);
        }
        if (remaining_.empty()) {
            return std::nullopt;
        }
        const auto tag = remaining_.front();
        remaining_     = remaining_.subspan(1);
        auto value     = Data(Tag(tag), depth);
        if (value && (tag & kWireReadOnly) != 0) {
            value->SetReadOnly();
        }
        return value;
    }

    /**
     * @brief Decode the payload specified by a stable wire tag.
     * @param tag Type used by the payload.
     * @param depth Number of nesting edges from the root.
     * @return Decoded node or no value on invalid input.
     */
    [[nodiscard]] std::optional<Value> Data(WireTag tag, std::size_t depth) noexcept {
        switch (tag) {
        case WireTag::NULL_VALUE:  return Value{};
        case WireTag::FALSE_VALUE: return Value(false);
        case WireTag::TRUE_VALUE:  return Value(true);
        case WireTag::INT64:
            if (const auto word = Word()) {
                return Value(std::bit_cast<std::int64_t>(*word));
            }
            return std::nullopt;
        case WireTag::UINT64:
            if (const auto word = Word()) {
                return Value(*word);
            }
            return std::nullopt;
        case WireTag::DOUBLE:
            if (const auto word = Word()) {
                const auto number = WireNumberCast<double>(*word);
                if (std::isfinite(number)) {
                    return Value(number);
                }
            }
            return std::nullopt;
        case WireTag::STRING: return ByteValue(Type::STRING);
        case WireTag::BUFFER: return ByteValue(Type::BUFFER);
        case WireTag::ARRAY:  return Array(depth);
        case WireTag::OBJECT: return Object(depth);
        }
        return std::nullopt;
    }

    /**
     * @brief Copy one text or buffer leaf directly into its final representation.
     * @param type Type of the byte range.
     * @return Owned value or a failure.
     */
    [[nodiscard]] std::optional<Value> ByteValue(Type type) noexcept {
        const auto bytes = Bytes();
        if (!bytes) {
            return std::nullopt;
        }
        static_assert(sizeof(Value::Storage::text_) == sizeof(Value::Storage::bytes_));
        if (bytes->size() <= sizeof(Value::Storage::bytes_)) {
            if (type == Type::STRING) {
                return Value(
                    std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
            }
            return Value::Buffer(*bytes);
        }
        if (bytes->size() > (std::numeric_limits<std::size_t>::max)() - sizeof(Payload)) {
            return FailFrame(CodecError::LIMIT_EXCEEDED);
        }
        auto* payload = Payload::TryAllocate(type, bytes->size());
        if (!payload) {
            return FailFrame(CodecError::OUT_OF_MEMORY);
        }
        std::memcpy(payload->Data<std::uint8_t>(), bytes->data(), bytes->size());
        payload->size_ = bytes->size();
        return Value(type, payload);
    }

    /**
     * @brief Decode a sequence directly into packed Val storage.
     * @param depth Number of nesting edges from the root.
     * @return Array or a failure.
     */
    [[nodiscard]] std::optional<Value> Array(std::size_t depth) noexcept {
        const auto count = Length();
        // Each child requires a tag. Reject impossible counts before allocating storage.
        if (!count || *count > remaining_.size()) {
            return std::nullopt;
        }
        if (*count == 0) {
            return Value(Type::ARRAY, nullptr);
        }
        constexpr auto maxItems =
            ((std::numeric_limits<std::size_t>::max)() - sizeof(Payload)) / sizeof(Value);
        if (*count > maxItems || depth == kWireDepth) {
            return FailFrame(CodecError::LIMIT_EXCEEDED);
        }
        auto* payload = Payload::TryAllocate(Type::ARRAY, *count * sizeof(Value));
        if (!payload) {
            return FailFrame(CodecError::OUT_OF_MEMORY);
        }
        // The owned result destroys exactly the children initialized before a failure.
        Value array(Type::ARRAY, payload);
        auto* items = payload->Data<Value>();
        for (std::size_t index = 0; index < *count; ++index) {
            auto item = Node(depth + 1);
            if (!item) {
                return std::nullopt;
            }
            std::construct_at(items + index, std::move(*item));
            ++payload->size_;
        }
        return array;
    }

    /**
     * @brief Decode ordered keys and children, rejecting duplicate wire keys.
     * @param depth Number of nesting edges from the root.
     * @return Object or a failure.
     */
    [[nodiscard]] std::optional<Value> Object(std::size_t depth) noexcept {
        const auto count = Length();
        // Each member needs a key length byte and a tag byte.
        if (!count || *count > remaining_.size() / 2) {
            return std::nullopt;
        }
        if (*count == 0) {
            return Value(Type::OBJECT, nullptr);
        }
        constexpr auto maxMembers = (std::numeric_limits<std::ptrdiff_t>::max)() / sizeof(Member);
        if (*count > kMaxObjectMembers || *count > maxMembers || depth == kWireDepth) {
            return FailFrame(CodecError::LIMIT_EXCEEDED);
        }
        std::array<Member, 4> local;
        if (*count <= local.size()) {
            return ObjectMembers(std::span(local).first(*count), depth);
        }
        std::unique_ptr<Member[]> members(new (std::nothrow) Member[*count]);
        if (!members) {
            return FailFrame(CodecError::OUT_OF_MEMORY);
        }
        return ObjectMembers({members.get(), *count}, depth);
    }

    /**
     * @brief Read an object's members and move them into a single packed block.
     * @param members Initialized scratch slots, one per member.
     * @param depth Number of nesting edges from the root.
     * @return Packed object or a failure.
     */
    [[nodiscard]] std::optional<Value> ObjectMembers(
        std::span<Member> members,
        std::size_t       depth) noexcept {
        for (auto& member : members) {
            const auto key = Bytes();
            if (!key) {
                return std::nullopt;
            }
            auto value = Node(depth + 1);
            if (!value) {
                return std::nullopt;
            }
            member = {
                {reinterpret_cast<const char*>(key->data()), key->size()},
                std::move(*value)
            };
        }
        bool  exceedsLimit;
        auto* payload = TryPackMovedObject(members, exceedsLimit);
        if (!payload) {
            return FailFrame(exceedsLimit ? CodecError::LIMIT_EXCEEDED : CodecError::OUT_OF_MEMORY);
        }
        Value object(Type::OBJECT, payload);
        return payload->size_ == members.size() ? std::optional(std::move(object)) : std::nullopt;
    }
};

}  // namespace XOS::Val::Detail

namespace XOS::Val {

/**
 * @brief Validate one complete frame and reconstruct its owned value.
 * @param input Wire bytes to decode.
 * @param error Optional codec status output.
 * @return Value or no value on failure.
 */
std::optional<Value> Deserialize(std::span<const std::uint8_t> input, CodecError* error) noexcept {
    if constexpr (!Detail::kWireSupported) {
        Detail::SetCodecError(error, CodecError::UNSUPPORTED);
        return std::nullopt;
    }
    Detail::Decoder decoder(input);
    auto            value = decoder.Frame();
    Detail::SetCodecError(error, value ? CodecError::NONE : decoder.Error());
    return value;
}

/**
 * @brief Adopt the original allocation for a binary frame, or decode other frames normally.
 * @param input Wire allocation, retained by the result when possible.
 * @param error Optional codec status output.
 * @return An owned value or no value with the original input unchanged.
 */
std::optional<Value> DeserializeOwned(
    std::vector<std::uint8_t>&& input,
    CodecError*                 error) noexcept {
    if constexpr (!Detail::kWireSupported) {
        Detail::SetCodecError(error, CodecError::UNSUPPORTED);
        return std::nullopt;
    }
    Detail::Decoder decoder(input);
    auto            value = decoder.OwnedFrame(input);
    Detail::SetCodecError(error, value ? CodecError::NONE : decoder.Error());
    return value;
}

/**
 * @brief Validate and inspect a binary frame without copying its payload.
 * @param input Wire bytes that outlive the view.
 * @return Borrowed raw buffer or no value for malformed input or other types.
 */
std::optional<std::span<const std::uint8_t>> DeserializeBufferView(
    std::span<const std::uint8_t> input) noexcept {
    if constexpr (!Detail::kWireSupported) {
        return std::nullopt;
    }
    return Detail::Decoder(input).BufferView();
}

}  // namespace XOS::Val
