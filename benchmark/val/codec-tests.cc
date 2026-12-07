/**
 * @file codec-tests.cc
 * @brief Exercises wire fixtures, invalid frames, and zero-copy codec paths.
 */

#include "codec-tests.h"

#include "components/val/codec.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <utility>

namespace XOS::Val::Test {
namespace {

/**
 * @brief Abort with the property that failed.
 * @param condition Required property.
 * @param message Assertion description.
 */
void Check(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(EXIT_FAILURE);
    }
}

/** @brief Compare a value's encoded form with a complete wire frame. */
bool EncodesAs(const Value& value, std::span<const std::uint8_t> expected) {
    const auto frame = Serialize(value);
    return frame && std::ranges::equal(frame->Bytes(), expected);
}

/** @brief Copy an encoded frame for tests that modify or hand off wire storage. */
std::vector<std::uint8_t> CopyWire(const Value& value) {
    const auto frame = Serialize(value);
    Check(frame.has_value(), "Could not encode a test fixture");
    return {frame->Bytes().begin(), frame->Bytes().end()};
}

/**
 * @brief Verify binary compatibility and a mixed tree's round trip.
 */
void TestRoundTrip() {
    constexpr auto minSigned   = (std::numeric_limits<std::int64_t>::min)();
    constexpr auto maxUnsigned = (std::numeric_limits<std::uint64_t>::max)();
    const auto     binary      = Value::Buffer({0, 0xff, 0xa5, 3, 4, 5, 6, 7, 8});
    auto           text        = Value(std::string_view("a\0b", 3));
    text.SetReadOnly();
    auto tree = Value::Object({
        {    "null",                                                     nullptr},
        {   "false",                                                       false},
        {    "true",                                                        true},
        {  "signed",                                                   minSigned},
        {"unsigned",                                                 maxUnsigned},
        { "decimal",                                                        -0.0},
        {    "text",                                                        text},
        {    "data",                                                      binary},
        {   "empty",                                           Value::Buffer({})},
        {"children", Value::Array({Value::Object({}), Value::Array({}), binary})},
    });
    tree.SetReadOnly();
    const auto frame = Serialize(tree);
    Check(frame.has_value(), "Could not encode a mixed tree");
    const auto bytes = frame->Bytes();
    Check(SerializedSize(tree) == bytes.size(), "Mixed tree size did not match the wire frame");
    CodecError error   = CodecError::INVALID_FRAME;
    const auto decoded = Deserialize(bytes, &error);
    Check(
        decoded && error == CodecError::NONE && decoded->GetType() == Type::OBJECT &&
            decoded->IsReadOnly() && EncodesAs(*decoded, bytes),
        "Mixed tree lost wire data or read-only state");
    Check(
        (*decoded)["null"]->IsNull() && (*decoded)["false"]->As<bool>() == false &&
            (*decoded)["true"]->As<bool>() == true &&
            (*decoded)["signed"]->As<std::int64_t>() == minSigned &&
            (*decoded)["unsigned"]->As<std::uint64_t>() == maxUnsigned &&
            std::signbit(*(*decoded)["decimal"]->As<double>()),
        "Mixed tree changed scalar contents");
    Check(
        (*decoded)["text"]->GetString() == text.GetString() && (*decoded)["text"]->IsReadOnly() &&
            std::ranges::equal(*(*decoded)["data"]->GetBuffer(), *binary.GetBuffer()) &&
            (*decoded)["empty"]->GetBuffer()->empty() &&
            (*decoded)["children"]->At(0)->GetType() == Type::OBJECT,
        "Mixed tree lost exact string, buffer, or array contents");

    const std::vector<std::uint8_t> expected{
        0x56, 0x41, 0x4c, 1, 3, 0xfe, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
    Check(EncodesAs(Value(-2), expected), "Signed wire fixture changed");
    std::vector<std::uint8_t> output(bytes.size() + 8, 0xa5);
    Check(
        SerializeInto(tree, output) == bytes.size() &&
            std::ranges::equal(std::span(output).first(bytes.size()), bytes) &&
            std::ranges::all_of(
                std::span(output).subspan(bytes.size()), [](auto byte) { return byte == 0xa5; }),
        "SerializeInto changed the wrong bytes");
    std::ranges::fill(output, 0xa5);
    Check(
        !SerializeInto(tree, std::span(output).first(bytes.size() - 1), &error) &&
            error == CodecError::OUTPUT_TOO_SMALL &&
            std::ranges::all_of(output, [](auto byte) { return byte == 0xa5; }),
        "SerializeInto modified an undersized destination");
}

/**
 * @brief Prove that segmentation and adoption preserve the exact original buffer address.
 */
void TestBufferFrames() {
    for (const auto length :
         {std::size_t{0}, std::size_t{8}, std::size_t{9}, std::size_t{128}, std::size_t{65536}}) {
        auto buffer = Value::TakeBuffer(std::vector<std::uint8_t>(length, 0xda));
        buffer.SetReadOnly();
        const auto parts = SerializeBufferParts(buffer);
        auto       wire  = CopyWire(buffer);
        Check(
            parts && parts->payload_.data() == buffer.GetBuffer()->data(),
            "Buffer segments did not borrow the original payload");
        Check(
            std::ranges::equal(parts->Header(), std::span(wire).first(parts->header_size_)) &&
                std::ranges::equal(parts->payload_, std::span(wire).subspan(parts->header_size_)),
            "Segmented frame differed from the contiguous format");
        const auto borrowed = DeserializeBufferView(wire);
        Check(
            borrowed && borrowed->data() == wire.data() + parts->header_size_ &&
                borrowed->size() == length,
            "Borrowed buffer did not locate the original encoded bytes");
        const auto* address = borrowed->data();
        const auto  owned   = DeserializeOwned(std::move(wire));
        Check(
            owned && owned->IsReadOnly() && owned->GetBuffer()->size() == length && wire.empty() &&
                (length <= 8 || owned->GetBuffer()->data() == address),
            "Owned decode copied a large buffer or lost its flag");
        const auto clone = owned->Clone();
        Check(
            std::ranges::equal(*clone.GetBuffer(), *owned->GetBuffer()) &&
                (length <= 8 || clone.GetBuffer()->data() != owned->GetBuffer()->data()),
            "Cloning a received buffer shared its allocation");
    }
    const Value text("raw");
    const auto  textWire = CopyWire(text);
    Check(
        !SerializeBufferParts(text) && !DeserializeBufferView(textWire),
        "Binary fast path accepted a text value");
}

/**
 * @brief Reject malformed input and enforce identical nesting limits in both directions.
 */
void TestInvalidFrames() {
    const auto object = Value::Object({
        {"a", Value::Array({1, "text"})}
    });
    auto       wire   = CopyWire(object);
    for (std::size_t length = 0; length < wire.size(); ++length) {
        Check(!Deserialize(std::span(wire).first(length)), "Codec accepted a truncated frame");
    }
    wire.push_back(0);
    const auto copy  = wire;
    CodecError error = CodecError::NONE;
    Check(
        !DeserializeOwned(std::move(wire), &error) && error == CodecError::INVALID_FRAME &&
            wire == copy,
        "Bad frame consumed its input or reported the wrong error");

    const std::array<std::vector<std::uint8_t>, 8> invalid{
        std::vector<std::uint8_t>{0x56, 0x41, 0x4c, 2, 0},
        {0x56, 0x41, 0x4c, 1, 0x7f},
        {0x56, 0x41, 0x4c, 1, 7, 0x80, 0},
        {0x56, 0x41, 0x4c, 1, 7, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 2},
        {0x56, 0x41, 0x4c, 1, 7, 9, 1},
        {0x56, 0x41, 0x4c, 1, 8, 0xff, 0x7f, 0},
        {0x56, 0x41, 0x4c, 1, 9, 2, 1, 'a', 0, 1, 'a', 0},
        {0x56, 0x41, 0x4c, 1, 5, 0, 0, 0, 0, 0, 0, 0xf0, 0x7f},
    };
    for (const auto& bad : invalid) {
        Check(!Deserialize(bad) && !DeserializeBufferView(bad), "Malformed fixture was accepted");
    }

    Value chain;
    for (int level = 0; level < 128; ++level) {
        chain = Value::Array({chain});
    }
    auto deepest = CopyWire(chain);
    Check(Deserialize(deepest).has_value(), "Codec rejected a value at the depth limit");
    chain = Value::Array({chain});
    std::array<std::uint8_t, 16> destination{};
    Check(
        !SerializedSize(chain) && !SerializeInto(chain, destination, &error) &&
            error == CodecError::LIMIT_EXCEEDED &&
            std::ranges::all_of(destination, [](auto byte) { return byte == 0; }),
        "Encoder accepted nesting beyond its limit");
    deepest.insert(deepest.begin() + 4, {8, 1});
    Check(
        !Deserialize(deepest, &error) && error == CodecError::LIMIT_EXCEEDED,
        "Decoder accepted nesting beyond its limit");
}

/**
 * @brief Verify canonical re-encoding across deterministic binary mutations.
 */
void TestMutations() {
    const auto data  = Value::Object({
        {"binary",    Value::Buffer({0, 2, 4, 8, 16, 32})},
        {"nested", Value::Array({1, 2.5, "value", false})}
    });
    const auto valid = CopyWire(data);
    auto       state = std::uint32_t{1};
    for (std::size_t index = 0; index < 12000; ++index) {
        state               = state * UINT32_C(1664525) + UINT32_C(1013904223);
        auto       bytes    = valid;
        const auto position = (state >> 16) % bytes.size();
        bytes[position] ^= static_cast<std::uint8_t>(state);
        if (index % 3 == 0) {
            bytes.resize((state >> 8) % valid.size());
        }
        if (const auto decoded = Deserialize(bytes)) {
            Check(EncodesAs(*decoded, bytes), "Decoder accepted a noncanonical frame");
        }
    }
}

}  // namespace

/**
 * @brief Run the codec's fixtures, boundary cases and deterministic mutation checks.
 */
void RunCodecTests() {
    TestRoundTrip();
    TestBufferFrames();
    TestInvalidFrames();
    TestMutations();
}

}  // namespace XOS::Val::Test
