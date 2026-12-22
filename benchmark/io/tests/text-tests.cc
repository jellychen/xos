/**
 * @file text-tests.cc
 * @brief Validates native codec boundaries, newline handling, and text cursor cookies.
 */

#include "test-support.h"

#include <array>

namespace XOS::IO::Test {

namespace {

/**
 * @brief Emits at most one byte per read to split code units and newline sequences.
 */
class ByteSource final : public RawIOBase {
public:

    /**
     * @brief Borrow fixture bytes for the life of the source.
     * @param bytes Borrowed data that outlives the source.
     * @param blockAt Byte position at which to report would-block once.
     */
    explicit ByteSource(std::string_view bytes, std::size_t blockAt = kReadAll)
        : bytes_(bytes), block_at_(blockAt) {
    }

    /**
     * @brief Report read access.
     * @return True until close.
     */
    bool IsReadable() const noexcept override {
        return !IsClosed();
    }

    /**
     * @brief Return one byte, a would-block error, or EOF.
     * @param output Borrowed destination.
     * @return Transfer count and status.
     */
    Transfer ReadInto(std::span<std::byte> output) override {
        if (next_ == block_at_) {
            block_at_ = kReadAll;
            return {0, std::make_error_code(std::errc::operation_would_block)};
        }
        if (output.empty() || next_ == bytes_.size()) {
            return {};
        }
        output.front() = static_cast<std::byte>(static_cast<unsigned char>(bytes_[next_++]));
        return {1, {}};
    }

private:

    /**
     * @brief Borrowed bytes, scheduled would-block, and consumed byte count.
     */
    std::string_view bytes_;
    std::size_t      block_at_;
    std::size_t      next_ = 0;
};

/**
 * @brief Check fixed byte sequences independently of the encoder or decoder implementation.
 * @throws std::runtime_error On codec mismatches.
 */
void CheckCodecs() {
    constexpr std::u32string_view                   kScalars    = U"\u00e9\U0001f600";
    constexpr std::pair<Encoding, std::string_view> kExpected[] = {
        {    Encoding::UTF8,              "\xc3\xa9\xf0\x9f\x98\x80"},
        {Encoding::UTF16_LE,         {"\xe9\x00\x3d\xd8\x00\xde", 6}},
        {Encoding::UTF16_BE,         {"\x00\xe9\xd8\x3d\xde\x00", 6}},
        {Encoding::UTF32_LE, {"\xe9\x00\x00\x00\x00\xf6\x01\x00", 8}},
        {Encoding::UTF32_BE, {"\x00\x00\x00\xe9\x00\x01\xf6\x00", 8}},
    };
    for (const auto& [encoding, bytes] : kExpected) {
        const TextOptions options{.encoding_ = encoding};
        TextIOWrapper     input(std::make_unique<ByteSource>(bytes), options);
        Require(
            Take(input.Read(1)) == U"\u00e9", "read counts characters across native boundaries");
        Require(Take(input.Read()) == U"\U0001f600", "decode known multibyte scalar");
        auto          output = std::make_unique<BytesIO>();
        auto*         raw    = output.get();
        TextIOWrapper writer(std::move(output), options);
        const auto    written = writer.Write(kScalars);
        Require(written.count_ == 2 && !written.error_ && !writer.Flush(), "write two code points");
        Require(AsChars(Take(raw->GetValue())) == bytes, "encode the known bytes");
    }
    Require(
        Take(TextEncoding("ISO-8859-1")) == Encoding::LATIN1 &&
            Take(TextEncoding()) == Encoding::UTF8,
        "resolve an explicit alias and the default codec");
    Require(!TextEncoding("other-encoding"), "report unsupported codecs");
    TextIOWrapper latin(std::make_unique<ByteSource>("\xe9"), {.encoding_ = Encoding::LATIN1});
    Require(Take(latin.Read()) == U"\u00e9", "Latin-1 accepts all 8-bit values");
}

/**
 * @brief Check signatures that span raw reads, select byte order, and survive a text seek.
 * @throws std::runtime_error If a signature is misread or duplicated.
 */
void CheckSignatures() {
    constexpr std::pair<Encoding, std::string_view> kSigned[] = {
        {Encoding::UTF8_SIG,
         {"\xef\xbb\xbf"
         "AB",
         5} },
        {   Encoding::UTF16,
         {"\xfe\xff\x00"
         "A\x00"
         "B",
         6} },
        {Encoding::UTF16, {"\xff\xfe\x41\x00\x42\x00", 6}},
        {Encoding::UTF32, {"\x00\x00\xfe\xff\x00\x00\x00\x41\x00\x00\x00\x42", 12}},
        {   Encoding::UTF32,
         {"\xff\xfe\x00\x00"
         "A\x00\x00\x00"
         "B\x00\x00\x00",
         12}},
    };
    for (const auto& [encoding, signedBytes] : kSigned) {
        TextIOWrapper reader(std::make_unique<ByteSource>(signedBytes, 1), {.encoding_ = encoding});
        const auto    blocked = reader.Read();
        Require(
            !blocked && WouldBlock(blocked.GetError()), "retain partial signature on would-block");
        Require(Take(reader.Read()) == U"AB", "consume the signature and use its byte order");

        TextIOWrapper seekable(
            std::make_unique<BytesIO>(AsBytes(signedBytes)), {.encoding_ = encoding});
        Require(Take(seekable.Read(1)) == U"A", "read first signed character");
        const auto saved = Take(seekable.Tell());
        Require(Take(seekable.Seek(0)) == 0 && Take(seekable.Seek(saved)) == saved &&
                    Take(seekable.Read()) == U"B",
                "restore byte order after rewind without rereading the signature");

        auto          bytes = std::make_unique<BytesIO>();
        auto*         raw   = bytes.get();
        TextIOWrapper writer(std::move(bytes), {.encoding_ = encoding});
        Require(
            writer.Write(U"A").count_ == 1 && writer.Write(U"B").count_ == 1,
            "write across multiple calls with one signature");
        Require(
            !writer.Flush() && Take(raw->GetValue()).size() == signedBytes.size(),
            "one encoded signature precedes the payload");
        Require(
            Take(writer.Seek(0)) == 0 && Take(writer.Read(1)) == U"A", "rewind through signature");
        const auto cookie = Take(writer.Tell());
        Require(
            Take(writer.Read()) == U"B" && Take(writer.Seek(cookie)) == cookie &&
                Take(writer.Read()) == U"B",
            "restore byte order when seeking after a signature");
    }
    TextIOWrapper optional(std::make_unique<ByteSource>("A", 1), {.encoding_ = Encoding::UTF8_SIG});
    Require(Take(optional.Read(1)) == U"A", "ordinary UTF-8 does not wait for a full signature");
    TextIOWrapper required(
        std::make_unique<ByteSource>(std::string_view("A\x00", 2)), {.encoding_ = Encoding::UTF16});
    const auto missing = required.Read();
    Require(
        !missing && missing.GetError() == std::errc::illegal_byte_sequence,
        "BOM-aware UTF-16 requires a signature");
}

/**
 * @brief Check strict errors, replacement, ignored bytes, and surrogate-escaped round trips.
 * @throws std::runtime_error On a failed error-policy assertion.
 */
void CheckErrors() {
    constexpr std::string_view kBroken =
        "\xe2\x82"
        "A\xff";
    TextIOWrapper strict(std::make_unique<ByteSource>(kBroken));
    const auto    invalid = strict.Read();
    Require(
        !invalid && invalid.GetError() == std::errc::illegal_byte_sequence,
        "strict UTF-8 rejects invalid data");
    TextIOWrapper replace(std::make_unique<ByteSource>(kBroken), {.errors_ = ErrorPolicy::REPLACE});
    Require(Take(replace.Read()) == U"\ufffdA\ufffd", "replace each maximal malformed prefix");
    TextIOWrapper ignore(std::make_unique<ByteSource>(kBroken), {.errors_ = ErrorPolicy::IGNORE});
    Require(Take(ignore.Read()) == U"A", "ignore malformed sequences");
    TextIOWrapper preserve(
        std::make_unique<ByteSource>(kBroken), {.errors_ = ErrorPolicy::SURROGATE_ESCAPE});
    const auto saved = Take(preserve.Read());
    Require(
        saved.size() == 4 && saved[0] == 0xdce2 && saved[1] == 0xdc82 && saved[3] == 0xdcff,
        "escape invalid source bytes");
    auto          data = std::make_unique<BytesIO>();
    auto*         raw  = data.get();
    TextIOWrapper roundtrip(std::move(data), {.errors_ = ErrorPolicy::SURROGATE_ESCAPE});
    Require(
        roundtrip.Write(saved).count_ == 4 && !roundtrip.Flush(),
        "encode unmodified surrogate escapes");
    Require(AsChars(Take(raw->GetValue())) == kBroken, "recover the original invalid bytes");
    TextIOWrapper ascii(std::make_unique<BytesIO>(), {.encoding_ = Encoding::ASCII});
    const auto    partial = ascii.Write(U"A\u00e9");
    Require(
        partial.count_ == 1 && partial.error_ == std::errc::illegal_byte_sequence,
        "report source progress before an encoding error");
}

/**
 * @brief Check line endings at native chunk boundaries and across a saved cursor.
 * @throws std::runtime_error On a failed newline assertion.
 */
void CheckNewlines() {
    TextIOWrapper nonblocking(std::make_unique<ByteSource>("\r\nend\r", 1));
    const auto    blocked = nonblocking.ReadLine();
    Require(!blocked && WouldBlock(blocked.GetError()), "retain CR until LF availability is known");
    Require(Take(nonblocking.ReadLine()) == U"\n", "resume split CRLF after would-block");
    Require(Take(nonblocking.ReadLine()) == U"end\n", "normalize final CR");
    Require(
        nonblocking.GetNewlines() == (NewlineKind::CRLF | NewlineKind::CR),
        "track normalized spellings");

    TextIOWrapper preserve(
        std::make_unique<BytesIO>(AsBytes("a\r\nb")), {.newline_ = Newline::UNIVERSAL_PRESERVE});
    Require(Take(preserve.Read(2)) == U"a\r", "line limit can split preserved CRLF");
    const auto cookie = Take(preserve.Tell());
    Require(Take(preserve.ReadLine()) == U"\n", "the pending LF completes the line");
    Require(
        Take(preserve.Seek(cookie)) == cookie && Take(preserve.ReadLine()) == U"\n",
        "text cookie restores pending newline state");
    const auto unsupported = preserve.Reconfigure({.encoding_ = Encoding::ASCII});
    Require(IsUnsupported(unsupported), "reject conversion changes after reading");
    Require(
        Take(preserve.Seek(0)) == 0 && !preserve.Reconfigure({.encoding_ = Encoding::ASCII}),
        "permit changing conversion at the beginning");

    IncrementalNewlineDecoder decoder;
    Require(
        decoder.Decode(U"a\r") == U"a" && decoder.Decode(U"\nb\r", true) == U"\nb\n",
        "incremental newline decoder carries one CR across chunks");
}

}  // namespace

/**
 * @brief Run independent native text assertions.
 * @throws std::runtime_error On failure.
 */
void TestText() {
    CheckCodecs();
    CheckSignatures();
    CheckErrors();
    CheckNewlines();
}

}  // namespace XOS::IO::Test
