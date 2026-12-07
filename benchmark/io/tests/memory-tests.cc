/**
 * @file memory-tests.cc
 * @brief Verifies cursor, line, and storage behavior of BytesIO and StringIO.
 */

#include "test-support.h"

namespace XOS::IO::Test {

namespace {

/**
 * @brief Exercise sparse writes and pinning, including a view surviving its original stream.
 * @throws std::runtime_error On a failed assertion.
 */
void CheckBytesIO() {
    BytesIO bytes(AsBytes("abc"));
    {
        auto view          = Take(bytes.GetBuffer());
        auto copy          = view;
        copy.GetBytes()[1] = std::byte{'X'};
        Require(AsChars(Take(bytes.GetValue())) == "aXc", "view mutation must be visible");
        Require(bytes.Close() == std::errc::device_or_resource_busy, "view prevents closing");
        const auto truncate = bytes.Truncate(1);
        Require(
            !truncate && truncate.GetError() == std::errc::device_or_resource_busy,
            "view prevents truncating");
        Require(
            bytes.Write(AsBytes("z")).error_ == std::errc::device_or_resource_busy,
            "view prevents writes");
    }
    Require(Take(bytes.Seek(5)) == 5, "seek beyond the current end");
    Require(bytes.Write(AsBytes("z")).count_ == 1, "write after a gap");
    Require(
        AsChars(Take(bytes.GetValue())) == std::string_view("aXc\0\0z", 6), "fill gap with zeros");
    const auto tooFar = bytes.Seek(std::numeric_limits<std::int64_t>::max(), SeekOrigin::CURRENT);
    Require(!tooFar && Take(bytes.Tell()) == 6, "reject cursor overflow without moving");
    Require(Take(bytes.Truncate(3)) == 3 && Take(bytes.Tell()) == 6, "truncate preserves cursor");
    Require(
        Take(bytes.Truncate(50)) == 50 && Take(bytes.GetValue()).size() == 3,
        "memory truncation never extends");
    Require(!bytes.Close() && !bytes.Close(), "close is idempotent");
    Require(
        bytes.ReadInto({}).error_ == std::errc::bad_file_descriptor,
        "closed state takes precedence");

    auto stream   = std::make_unique<BytesIO>(AsBytes("held"));
    auto retained = Take(stream->GetBuffer());
    stream.reset();
    Require(AsChars(retained.GetBytes()) == "held", "export holds storage after destruction");
}

/**
 * @brief Verify UTF-32 character positions and all supported in-memory newline policies.
 * @throws std::runtime_error On a failed assertion.
 */
void CheckStringIO() {
    StringIO string(U"\u00e9\r\n\U0001f600\rlast\n", Newline::UNIVERSAL);
    Require(
        Take(string.ReadLine()) == U"\u00e9\n" && Take(string.Tell()) == 2,
        "normalize CRLF and count code points");
    Require(Take(string.ReadLine(1)) == U"\U0001f600", "line limit counts a full scalar");
    Require(Take(string.ReadLine()) == U"\n", "consume the remaining line ending");
    Require(Take(string.ReadLine()) == U"last\n", "read the last line");
    Require(
        string.GetNewlines() == (NewlineKind::CR | NewlineKind::LF | NewlineKind::CRLF),
        "track original newlines");
    Require(
        Take(string.Seek(12)) == 12 && string.Write(U"q").count_ == 1, "sparse character write");
    Require(Take(string.GetValue())[11] == U'\0', "sparse character write fills its gap");
    StringIO literal(U"a\rb\r\nc\n", Newline::UNIVERSAL_PRESERVE);
    Require(
        Take(literal.ReadLines()) == std::vector<std::u32string>{U"a\r", U"b\r\n", U"c\n"},
        "preserve universal line spelling");
    StringIO fixed(U"a\nb\n", Newline::CRLF);
    Require(
        Take(fixed.ReadLines(1)) == std::vector<std::u32string>{U"a\r\n"},
        "readlines keeps a complete line");
    Require(Take(fixed.ReadLine()) == U"b\r\n", "fixed CRLF output and detection");
}

}  // namespace

/**
 * @brief Run in-memory cases in a process with no filesystem fixtures.
 * @throws std::runtime_error On a failed assertion.
 */
void TestMemory() {
    static_assert(Reader<BytesIO, Bytes> && Writer<BytesIO, std::span<const std::byte>>);
    static_assert(Reader<StringIO, std::u32string> && Writer<StringIO, std::u32string_view>);
    CheckBytesIO();
    CheckStringIO();
}

}  // namespace XOS::IO::Test
