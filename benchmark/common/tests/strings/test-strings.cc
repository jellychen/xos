/**
 * @file test-strings.cc
 * @brief Verifies Python-style byte operations, borrowed lifetimes and UTF-8 scalar boundaries.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/strings/ascii.h"
#include "../../../../common/strings/search.h"
#include "../../../../common/strings/split.h"
#include "../../../../common/strings/transform.h"
#include "../../../../common/strings/utf8.h"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Common::Tests {
namespace {

using namespace std::string_view_literals;

/**
 * @brief Check ASCII classification and case mapping for every possible byte.
 */
void TestAsciiByteDomain() {
    for (unsigned value = 0; value < 256; ++value) {
        const char             byte = static_cast<char>(value);
        const std::string_view text(&byte, 1);
        // Classifications are defined by ASCII byte values and independent of char signedness.
        const bool upper = value >= 0x41 && value <= 0x5a;
        const bool lower = value >= 0x61 && value <= 0x7a;
        const bool digit = value >= 0x30 && value <= 0x39;
        const bool space = value == 0x20 || (value >= 0x09 && value <= 0x0d);
        CHECK(IsAscii(text) == (value < 0x80));
        CHECK(IsAsciiAlpha(text) == (upper || lower));
        CHECK(IsAsciiDigit(text) == digit);
        CHECK(IsAsciiAlnum(text) == (upper || lower || digit));
        CHECK(IsAsciiSpace(text) == space);
        CHECK(IsAsciiControl(static_cast<unsigned char>(byte)) == (value <= 0x1f || value == 0x7f));
        CHECK(ToUpperAscii(text) == std::string(1, lower ? static_cast<char>(value - 0x20) : byte));
        CHECK(ToLowerAscii(text) == std::string(1, upper ? static_cast<char>(value + 0x20) : byte));
    }
    CHECK(!IsAsciiAlpha({}) && !IsAsciiDigit({}) && !IsAsciiAlnum({}) && !IsAsciiSpace({}));
    CHECK(!IsAsciiAlpha("A0") && !IsAsciiDigit("0z") && !IsAsciiAlnum("ab_"));
    CHECK(IsAsciiAlpha("AZaz") && IsAsciiDigit("019") && IsAsciiAlnum("aZ0"));

    // Compare embedded bytes and verify trimming borrows from the original storage.
    const auto text    = "\t Aa\0z \r\n"sv;
    const auto trimmed = TrimAsciiWhitespace(text);
    CHECK(trimmed.data() == text.data() + 2 && trimmed == "Aa\0z"sv);
    CHECK(EqualsIgnoreAsciiCase(trimmed, "aA\0Z"sv));
    CHECK(!EqualsIgnoreAsciiCase(trimmed, "aa"sv));
    CHECK(!EqualsIgnoreAsciiCase(trimmed, "Aa\0x"sv));
    CHECK(!EqualsIgnoreAsciiCase("\xc0"sv, "\xe0"sv));
    CHECK(TrimAsciiWhitespace(" \r\n\t\v\f").empty());
    CHECK(TrimAsciiWhitespace({}).empty());
}

/**
 * @brief Cover signed indices, backwards search and empty matches.
 */
void TestSearch() {
    constexpr auto kText = "ababa"sv;
    static_assert(XOS::Common::Slice(kText, -4, -1) == "bab");
    static_assert(XOS::Common::Slice(kText, std::numeric_limits<std::ptrdiff_t>::min(), 1) == "a");
    static_assert(XOS::Common::Slice(kText, 5, 1).empty());
    static_assert(XOS::Common::Find(kText, "aba", -4) == 2);
    static_assert(XOS::Common::Find(kText, "", 6) == std::string_view::npos);
    static_assert(XOS::Common::Find(kText, "", 5) == 5);
    static_assert(XOS::Common::ReverseFind(kText, "", 1, -1) == 4);
    static_assert(XOS::Common::ReverseFind(kText, "aba", 0, -1) == 0);
    static_assert(XOS::Common::Count(kText, "aba") == 1);
    static_assert(XOS::Common::Count(kText, "", 2, 2) == 1);
    static_assert(XOS::Common::Count(kText, "", 3, 1) == 0);
    static_assert(XOS::Common::StartsWith(kText, "bab", 1, -1));
    static_assert(XOS::Common::EndsWith(kText, "bab", 1, -1));
    static_assert(!XOS::Common::EndsWith(kText, "", 6));
    static_assert(XOS::Common::RemovePrefix("prefix/mid", "prefix/") == "mid");
    static_assert(XOS::Common::RemoveSuffix("mid.ext", ".ext") == "mid");
    static_assert(XOS::Common::Strip("xxaxbxy", "xy") == "axb");
    static_assert(XOS::Common::Strip(" \t\v\r\n\f").empty());
    static_assert(XOS::Common::Strip("\0_\0"sv, "\0"sv) == "_");
}

/**
 * @brief Compare runtime bounded searches to an independent window-and-match model.
 */
void TestSearchWindows() {
    using namespace XOS::Common;
    const std::string source("a\0aba", 5);
    CHECK(RemovePrefix(source, "a\0"sv) == "aba");
    CHECK(RemovePrefix(source, "other") == source);
    CHECK(RemoveSuffix(source, "aba") == "a\0"sv);
    CHECK(RemoveSuffix(source, "other") == source);
    CHECK(Strip(source, "a") == "\0ab"sv);
    CHECK(TrimAsciiWhitespace(" \tWord\r") == "Word");
    CHECK(EqualsIgnoreAsciiCase("Word", "wORD"));
    CHECK(!EqualsIgnoreAsciiCase("Word", "wORE"));
    CHECK(!EqualsIgnoreAsciiCase("Word", "word!"));
    const auto length = static_cast<std::ptrdiff_t>(source.size());
    const auto index  = [length](std::ptrdiff_t offset) {
        return static_cast<std::size_t>(
            std::clamp(offset < 0 ? length + offset : offset, std::ptrdiff_t{0}, length));
    };
    for (std::ptrdiff_t start = -7; start <= 7; ++start) {
        for (std::ptrdiff_t end = -7; end <= 7; ++end) {
            const auto first  = index(start);
            const auto last   = std::max(first, index(end));
            const auto window = std::string_view(source).substr(first, last - first);
            CHECK(Slice(source, start, end) == window);
            const bool valid = start <= length && index(end) >= first;
            for (const auto needle : {""sv, "a"sv, "\0a"sv, "aba"sv, "bad"sv}) {
                const auto expectedPosition = [&](std::size_t found) {
                    return valid && found != window.npos ? first + found : window.npos;
                };
                CHECK(Find(source, needle, start, end) == expectedPosition(window.find(needle)));
                CHECK(
                    ReverseFind(source, needle, start, end) ==
                    expectedPosition(window.rfind(needle)));
                CHECK(
                    StartsWith(source, needle, start, end) ==
                    (valid && window.starts_with(needle)));
                CHECK(EndsWith(source, needle, start, end) == (valid && window.ends_with(needle)));
                std::size_t matches = 0;
                if (valid) {
                    if (needle.empty()) {
                        matches = window.size() + 1;
                    } else {
                        auto remaining = window;
                        for (auto match = remaining.find(needle); match != remaining.npos;
                             match      = remaining.find(needle)) {
                            ++matches;
                            remaining.remove_prefix(match + needle.size());
                        }
                    }
                }
                CHECK(Count(source, needle, start, end) == matches);
            }
        }
    }
}

/**
 * @brief Check that split and partition preserve the input bytes, bounds and empty pieces.
 */
void TestSplit() {
    const std::string source = "left::middle::right";
    const auto        split  = XOS::Common::Split(source, "::", 1);
    CHECK((split == std::vector<std::string_view>{"left", "middle::right"}));
    CHECK(split[0].data() == source.data() && split[1].data() == source.data() + 6);
    const auto right = XOS::Common::ReverseSplit(source, "::", 1);
    CHECK((right == std::vector<std::string_view>{"left::middle", "right"}));
    CHECK((XOS::Common::Split("::::", "::") == std::vector<std::string_view>{"", "", ""}));
    CHECK((XOS::Common::Split("", ":") == std::vector<std::string_view>{""}));
    CHECK((XOS::Common::ReverseSplit("aaa", "aa") == std::vector<std::string_view>{"a", ""}));
    CHECK((XOS::Common::Split(" \t a \v b  c ") == std::vector<std::string_view>{"a", "b", "c"}));
    CHECK(
        (XOS::Common::Split(" \t a  b \n ", std::nullopt, 1) ==
         std::vector<std::string_view>{"a", "b \n "}));
    CHECK(
        (XOS::Common::ReverseSplit(" \t a  b \n ", std::nullopt, 1) ==
         std::vector<std::string_view>{" \t a", "b"}));
    CHECK((XOS::Common::Split(" a ", std::nullopt, 0) == std::vector<std::string_view>{"a "}));
    CHECK(
        (XOS::Common::ReverseSplit(" a ", std::nullopt, 0) == std::vector<std::string_view>{" a"}));
    CHECK(XOS::Common::Split(" \n").empty() && XOS::Common::ReverseSplit(" \n").empty());

    // Check that the matched separator refers into the source, including embedded NULs.
    const auto parts = XOS::Common::Partition(source, "::");
    CHECK(parts[1].data() == source.data() + 4 && parts[2] == "middle::right");
    CHECK(
        (XOS::Common::ReversePartition(source, "::") ==
         std::array<std::string_view, 3>{"left::middle", "::", "right"}));
    CHECK(
        (XOS::Common::ReversePartition("a", ":") == std::array<std::string_view, 3>{"", "", "a"}));
    CHECK((XOS::Common::Split("a\0b\0"sv, "\0"sv) == std::vector<std::string_view>{"a", "b", ""}));
    CHECK(
        (XOS::Common::SplitLines("\r\nx\ry\n", true) ==
         std::vector<std::string_view>{"\r\n", "x\r", "y\n"}));
    CHECK((XOS::Common::SplitLines("x\v y\r\n") == std::vector<std::string_view>{"x\v y"}));
    CHECK(XOS::Common::SplitLines("").empty());
    try {
        static_cast<void>(XOS::Common::Split("", ""));
        CHECK(false);
    } catch (const std::invalid_argument&) {
    }
}

/**
 * @brief Cover owned transforms, in-place ASCII and checked output lengths.
 */
void TestTransforms() {
    const std::array               pieces{"one"sv, ""sv, "three"sv};
    const std::vector<std::string> strings{"one", "", "three"};
    CHECK(XOS::Common::Join(pieces, "-") == "one--three");
    CHECK(XOS::Common::Join(strings, "-") == "one--three");
    CHECK(XOS::Common::Join(std::span<const std::string_view>{}, "-").empty());
    CHECK(XOS::Common::Replace("aaaaa", "aa", "b", 1) == "baaa");
    CHECK(XOS::Common::Replace("aaaaa", "aa", "") == "a");
    CHECK(XOS::Common::Replace("abc", "", "-", 2) == "-a-bc");
    CHECK(XOS::Common::Replace("abc", "", "-") == "-a-b-c-");
    CHECK(XOS::Common::Replace("", "", "-") == "-");
    CHECK(XOS::Common::Replace("a\0a"sv, "a", "b", 0) == "a\0a"sv);
    CHECK(XOS::Common::Replace("a\0a"sv, "a", "a") == "a\0a"sv);
    CHECK(XOS::Common::Pad("ab", 5, XOS::Common::StringAlignment::CENTER, '-') == "--ab-");
    CHECK(XOS::Common::Pad("a", 4, XOS::Common::StringAlignment::CENTER, '-') == "-a--");
    CHECK(XOS::Common::Pad("ab", 4, XOS::Common::StringAlignment::RIGHT) == "  ab");
    CHECK(XOS::Common::Pad("ab", 4, XOS::Common::StringAlignment::LEFT, '-') == "ab--");
    CHECK(XOS::Common::Pad("a\0b"sv, 2, XOS::Common::StringAlignment::CENTER) == "a\0b"sv);
    CHECK(XOS::Common::ZeroFill("-42", 6) == "-00042");
    CHECK(XOS::Common::ZeroFill("+", 3) == "+00");
    CHECK(XOS::Common::ZeroFill("012", 2) == "012");
    CHECK(XOS::Common::ZeroFill({}, 2) == "00");
    CHECK(XOS::Common::ExpandTabs("ab\tc\r\tz\nx\t", 4) == "ab  c\r    z\nx   ");
    CHECK(XOS::Common::ExpandTabs("a\tb\n\t", 0) == "ab\n");
    CHECK(XOS::Common::ExpandTabs("12345678\t\t\n\t!", 4) == "12345678        \n    !");
    CHECK(XOS::Common::ExpandTabs("x\0y\tz"sv, 4) == "x\0y z"sv);
    CHECK(XOS::Common::ExpandTabs("XX\r12345\tz", 4) == "XX\r12345   z");
    CHECK(XOS::Common::ExpandTabs("\tx", 0) == "x");
    CHECK(XOS::Common::ExpandTabs("unchanged\0\ntext"sv, 4) == "unchanged\0\ntext"sv);

    const auto table = XOS::Common::MakeTranslationTable("abc", "ABC");
    CHECK(XOS::Common::Translate("a(b)c", table, "()b") == "AC");
    CHECK(XOS::Common::Translate("a\0z"sv, table, "\0"sv) == "Az");
    try {
        static_cast<void>(XOS::Common::MakeTranslationTable("ab", "A"));
        CHECK(false);
    } catch (const std::invalid_argument&) {
    }
    constexpr auto kHuge = std::numeric_limits<std::size_t>::max();
    try {
        static_cast<void>(XOS::Common::ExpandTabs("\tx\t", kHuge));
        CHECK(false);
    } catch (const std::length_error&) {
    }

    std::string casing = "aZ-\xff";
    XOS::Common::UpperAsciiInPlace(casing);
    CHECK(casing == "AZ-\xff");
    XOS::Common::LowerAsciiInPlace(casing);
    CHECK(casing == "az-\xff");
    CHECK(XOS::Common::CapitalizeAscii("aBc") == "Abc");
    CHECK(XOS::Common::CapitalizeAscii("").empty());
    CHECK(XOS::Common::TitleAscii("THEY'RE hERE") == "They'Re Here");
    CHECK(XOS::Common::SwapAsciiCase("AbZ#") == "aBz#");
    CHECK(XOS::Common::IsAsciiTitle("They'Re Here") && !XOS::Common::IsAsciiTitle("they're"));
    CHECK(XOS::Common::IsAsciiLower("a1") && !XOS::Common::IsAsciiLower("1"));
    CHECK(XOS::Common::IsAsciiUpper("A1") && !XOS::Common::IsAsciiUpper("Aa"));
    CHECK(XOS::Common::IsAsciiAlnum("Aa9") && !XOS::Common::IsAsciiAlpha("Aa9"));
    CHECK(XOS::Common::IsAsciiDigit("09") && XOS::Common::IsAsciiSpace(" \t\r"));
    CHECK(XOS::Common::IsAscii("") && !XOS::Common::IsAscii("\xff"));
}

/**
 * @brief Check that Unicode scalar operations preserve complete UTF-8 encodings.
 */
void TestScalars() {
    constexpr auto                kEncoded = "a\xe4\xb8\xad\xf0\x9f\x98\x80\0"sv;
    constexpr std::u32string_view kDecoded{U"a\u4e2d\U0001f600\0", 4};
    CHECK(XOS::Common::CountUtf8(kEncoded) == 4);
    const auto middle = XOS::Common::SliceUtf8(kEncoded, -3, -1);
    CHECK(
        middle && *middle == "\xe4\xb8\xad\xf0\x9f\x98\x80" &&
        middle->data() == kEncoded.data() + 1);
    CHECK(XOS::Common::SliceUtf8(kEncoded, 3, 100) == "\0"sv);
    CHECK(XOS::Common::SliceUtf8("a\0b"sv, -2) == "\0b"sv);
    CHECK(XOS::Common::SliceUtf8(kEncoded, 1) == kEncoded.substr(1));
    const auto reversed = XOS::Common::SliceUtf8(kEncoded, 2, 1);
    CHECK(reversed && reversed->empty() && reversed->data() == kEncoded.data() + 4);
    const auto pastEnd = XOS::Common::SliceUtf8(kEncoded, 20);
    CHECK(pastEnd && pastEnd->empty() && pastEnd->data() == kEncoded.data() + kEncoded.size());
    CHECK(!XOS::Common::SliceUtf8("a\xff", 0, 1));
    CHECK(!XOS::Common::SliceUtf8(
        "\xff"
        "a",
        1));
    CHECK(!XOS::Common::SliceUtf8("a\xff", 0, 0));
    CHECK(XOS::Common::EncodeUtf8(kDecoded) == kEncoded);
    CHECK(XOS::Common::DecodeUtf8(kEncoded) == kDecoded);
    CHECK(!XOS::Common::DecodeUtf8("\xe4\xb8"));
    constexpr std::array<char32_t, 1> kSurrogate{0xd800};
    CHECK(!XOS::Common::EncodeUtf8(kSurrogate));

    // Failed decoding leaves the cursor intact, and NUL followed by end is unambiguous.
    auto malformed = "\xff"sv;
    CHECK(!XOS::Common::ConsumeUtf8(malformed) && malformed == "\xff"sv);
    auto cursor = "\0"sv;
    CHECK(XOS::Common::ConsumeUtf8(cursor) == U'\0' && cursor.empty());
    CHECK(!XOS::Common::ConsumeUtf8(cursor));
}

/**
 * @brief Exercise ASCII word boundaries, unaligned views and scalars crossing into the tail.
 */
void TestUtf8ValidationBoundaries() {
    for (std::size_t prefix = 0; prefix < 24; ++prefix) {
        std::string storage(1 + prefix, 'x');
        storage += "\xf0\x9f\x98\x80";
        storage += std::string(20 - prefix % 8, 'y');
        if (prefix != 0) {
            storage[1 + prefix / 2] = '\0';
        }
        const auto view = std::string_view(storage).substr(1);
        CHECK(IsValidUtf8(view));
        CHECK(!IsValidUtf8(view.substr(0, prefix + 3)));
        storage[1 + prefix + 1] = '!';
        CHECK(!IsValidUtf8(view));
    }
}

/**
 * @brief Exercise canonical UTF-8 encodings at every scalar width boundary.
 */
void TestUtf8Boundaries() {
    constexpr std::array<char32_t, 10> kScalars{
        0, 0x7f, 0x80, 0x7ff, 0x800, 0xd7ff, 0xe000, 0xffff, 0x10000, 0x10ffff};
    constexpr std::array kBytes{
        "\0"sv,
        "\x7f"sv,
        "\xc2\x80"sv,
        "\xdf\xbf"sv,
        "\xe0\xa0\x80"sv,
        "\xed\x9f\xbf"sv,
        "\xee\x80\x80"sv,
        "\xef\xbf\xbf"sv,
        "\xf0\x90\x80\x80"sv,
        "\xf4\x8f\xbf\xbf"sv};
    std::string encoded;
    for (std::size_t index = 0; index < kScalars.size(); ++index) {
        const auto start = encoded.size();
        CHECK(AppendUtf8(encoded, kScalars[index]));
        CHECK(std::string_view(encoded).substr(start) == kBytes[index]);
        auto cursor = kBytes[index];
        CHECK(ConsumeUtf8(cursor) == kScalars[index] && cursor.empty());
        for (std::size_t end = 1; end < kBytes[index].size(); ++end) {
            const auto prefix = kBytes[index].substr(0, end);
            cursor            = prefix;
            CHECK(!ConsumeUtf8(cursor) && cursor == prefix);
        }
    }

    CHECK(EncodeUtf8(kScalars) == encoded);
    CHECK(DecodeUtf8(encoded) == std::u32string_view(kScalars.data(), kScalars.size()));
    const auto length = encoded.size();
    for (const auto invalid : {char32_t{0xd800}, char32_t{0xdfff}, char32_t{0x110000}}) {
        CHECK(!AppendUtf8(encoded, invalid) && encoded.size() == length);
        CHECK(!EncodeUtf8(std::array{U'A', invalid, U'Z'}));
    }
}

}  // namespace

/**
 * @brief Run tests for borrowed byte operations and Unicode scalar support.
 */
void TestStrings() {
    TestAsciiByteDomain();
    TestSearch();
    TestSearchWindows();
    TestSplit();
    TestTransforms();
    TestScalars();
    TestUtf8ValidationBoundaries();
    TestUtf8Boundaries();
    // Protocol comparison folds only ASCII. UTF-8 accepts NUL but rejects invalid scalars.
    std::string header = "hEADer";
    CHECK(XOS::Common::EqualsIgnoreAsciiCase(header, "Header"));
    CHECK(!XOS::Common::EqualsIgnoreAsciiCase(header, "Header!"));
    header = "\xc3\x84";
    CHECK(!XOS::Common::EqualsIgnoreAsciiCase(header, "\xc3\xa4"));
    CHECK(XOS::Common::TrimAsciiWhitespace(" \t abc \v\r\n") == "abc");
    CHECK(XOS::Common::TrimAsciiWhitespace("\t ").empty());
    CHECK(XOS::Common::IsValidUtf8("\0\xe4\xb8\xad\xf0\x9f\x98\x80"sv));
    CHECK(XOS::Common::IsValidUtf8("\xf4\x8f\xbf\xbf"));
    CHECK(!XOS::Common::IsValidUtf8("\xf4\x90\x80\x80"));
    CHECK(!XOS::Common::IsValidUtf8("\xed\xa0\x80"));
    CHECK(!XOS::Common::IsValidUtf8("\xe0\x80\x80"));
    CHECK(!XOS::Common::IsValidUtf8("\xe4\xb8"));
}

}  // namespace XOS::Common::Tests
