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
    CHECK(XOS::Common::Pad("ab", 5, XOS::Common::StringAlignment::CENTER, '-') == "--ab-");
    CHECK(XOS::Common::Pad("a", 4, XOS::Common::StringAlignment::CENTER, '-') == "-a--");
    CHECK(XOS::Common::Pad("ab", 4, XOS::Common::StringAlignment::RIGHT) == "  ab");
    CHECK(XOS::Common::ZeroFill("-42", 6) == "-00042");
    CHECK(XOS::Common::ZeroFill("+", 3) == "+00");
    CHECK(XOS::Common::ExpandTabs("ab\tc\r\tz\nx\t", 4) == "ab  c\r    z\nx   ");
    CHECK(XOS::Common::ExpandTabs("a\tb\n\t", 0) == "ab\n");
    CHECK(XOS::Common::ExpandTabs("12345678\t\t\n\t!", 4) == "12345678        \n    !");
    CHECK(XOS::Common::ExpandTabs("x\0y\tz"sv, 4) == "x\0y z"sv);
    CHECK(XOS::Common::ExpandTabs("XX\r12345\tz", 4) == "XX\r12345   z");
    CHECK(XOS::Common::ExpandTabs("\tx", 0) == "x");

    const auto table = XOS::Common::MakeTranslationTable("abc", "ABC");
    CHECK(XOS::Common::Translate("a(b)c", table, "()b") == "AC");
    CHECK(XOS::Common::Translate("a\0z"sv, table, "\0"sv) == "Az");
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

}  // namespace

/**
 * @brief Run tests for borrowed byte operations and Unicode scalar support.
 */
void TestStrings() {
    TestSearch();
    TestSplit();
    TestTransforms();
    TestScalars();
    // Protocol comparison folds only ASCII. UTF-8 accepts NUL but rejects invalid scalars.
    CHECK(XOS::Common::EqualsIgnoreAsciiCase("hEADer", "Header"));
    CHECK(!XOS::Common::EqualsIgnoreAsciiCase("\xc3\x84", "\xc3\xa4"));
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
