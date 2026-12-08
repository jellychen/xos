/**
 * @file test-codec.cc
 * @brief Exercises Common's json contracts.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/json/codec.h"
#include "../../../../common/json/nlohmann/json.hpp"
#include "../../../../common/json/parser-input.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

using namespace std::string_view_literals;

namespace XOS::Common::Tests {
namespace {

/**
 * @brief Keep lexer offsets and the previous byte consistent across iterator increments.
 */
void CheckParserOffset() {
    constexpr auto kInput   = "x\0!"sv;
    std::size_t    offset   = 0;
    auto           position = Detail::JsonInputIterator{kInput.begin(), &offset};
    const auto     end      = Detail::JsonInputIterator{kInput.end(), &offset};
    CHECK(position != end && offset == 0);
    const auto first = position++;
    CHECK(*first == 'x' && *position == '\x01' && offset == 1);
    CHECK(*++position == '!' && offset == 2);
    CHECK(*position++ == '!' && position == end && offset == 3);
}

/**
 * @brief Compare lexical output with the bundled codec, including all ASCII escape cases.
 */
void CheckWriterCompatibility() {
    std::string text;
    for (unsigned byte = 0; byte < 128; ++byte) {
        text.push_back(static_cast<char>(byte));
    }
    text += "\xc3\xa9\xe4\xb8\xad\xf0\x9f\x98\x80";
    Value::Object object;
    object.entries_.try_emplace(text, Value(text));
    const auto encoded = WriteJson(Value(std::move(object)));
    const auto escaped = nlohmann::json(text).dump();
    CHECK(encoded && encoded.GetValue() == '{' + escaped + ':' + escaped + '}');
    CHECK(
        WriteJson(Value(std::numeric_limits<std::int64_t>::min())).GetValue() ==
        "-9223372036854775808");

    for (const double decimal :
         {0.0,
          -0.0,
          1.0,
          -1.25,
          1e-8,
          1e16,
          1e21,
          std::numeric_limits<double>::denorm_min(),
          std::numeric_limits<double>::min(),
          std::numeric_limits<double>::max(),
          std::nextafter(1.0, 2.0)}) {
        const auto actual = WriteJson(Value(decimal));
        CHECK(actual && actual.GetValue() == nlohmann::json(decimal).dump());
    }

    // Malformed input after a valid prefix must discard the entire partial output.
    const auto invalid = WriteJson(Value(Value::Array{Value("valid"), Value("prefix\xe4\xb8")}));
    CHECK(!invalid && invalid.GetError() == "JSON strings must contain valid UTF-8");
}

}  // namespace

/**
 * @brief Verify JSON grammar, typed values, round-tripping and recursion bounds.
 */
void TestJson() {
    CheckParserOffset();
    CheckWriterCompatibility();
    constexpr auto kDocument =
        R"({"z":[true,null,false],"text":"\u4e2d\ud83d\ude00\u0000\n","integer":9223372036854775807,"decimal":-1.25e2})"sv;
    auto document = XOS::Common::ParseJson(kDocument);
    CHECK(document);
    const auto& root = document.GetValue();
    CHECK(root.Find("z")->GetArray()->size() == 3 && (*root.Find("z")->GetArray())[1].IsNull());
    CHECK(*root.Find("text")->GetScalar<std::string>() == "\xe4\xb8\xad\xf0\x9f\x98\x80\0\n"sv);
    CHECK(
        *root.Find("integer")->GetScalar<std::int64_t>() ==
        std::numeric_limits<std::int64_t>::max());
    CHECK(*root.Find("decimal")->GetScalar<double>() == -125.0);
    const auto written = XOS::Common::WriteJson(root);
    CHECK(written && written.GetValue().starts_with(R"({"decimal":-125.0,)"));
    const auto reparsed = XOS::Common::ParseJson(written.GetValue());
    CHECK(reparsed && XOS::Common::WriteJson(reparsed.GetValue()).GetValue() == written.GetValue());

    const auto subnormal = ParseJson("4.9406564584124654e-324");
    CHECK(
        subnormal &&
        *subnormal.GetValue().GetScalar<double>() == std::numeric_limits<double>::denorm_min());
    const auto negativeZero = ParseJson("-0.0");
    CHECK(negativeZero && std::signbit(*negativeZero.GetValue().GetScalar<double>()));
    const auto zeroWithExponent = ParseJson("0e-999");
    CHECK(zeroWithExponent && *zeroWithExponent.GetValue().GetScalar<double>() == 0.0);
    const auto wideInteger = ParseJson("18446744073709551615");
    CHECK(wideInteger && *wideInteger.GetValue().GetScalar<double>() == 0x1p64);
    const auto longToken =
        ParseJson("0.123456789012345678901234567890123456789012345678901234567890123456789");
    CHECK(longToken && *longToken.GetValue().GetScalar<double>() == 0.12345678901234568);
    CHECK(!ParseJson("1e-999"));

    // Invalid structure, numeric grammar, escaping and UTF-8 should fail at a bounded offset.
    constexpr std::array kMalformed{
        ""sv,
        "  "sv,
        "null0"sv,
        R"({"a":1,"a":2})"sv,
        R"({"a":1,"\u0061":2})"sv,
        "[1,]"sv,
        "{\"x\":true,}"sv,
        "-"sv,
        "01"sv,
        "1."sv,
        "1e+"sv,
        "+2"sv,
        "1e999"sv,
        "\"line\nfeed\""sv,
        R"("\ud800")"sv,
        R"("\udc00")"sv,
        R"("\ud800\u0000")"sv,
        R"("\u123")"sv,
        R"("\x")"sv,
        "\"\xff\""sv,
        "\v[0]"sv,
        "null\0true"sv,
        "\"raw\0byte\""sv,
        "\xef\xbb\xbf{}"sv,
    };
    for (const auto text : kMalformed) {
        const auto result = XOS::Common::ParseJson(text);
        CHECK(
            !result && result.GetError().offset_ <= text.size() &&
            !result.GetError().message_.empty());
    }
    const auto allowedDepth = std::string(128, '[') + "0" + std::string(128, ']');
    const auto maximum      = XOS::Common::ParseJson(allowedDepth);
    CHECK(maximum && XOS::Common::WriteJson(maximum.GetValue()));
    CHECK(!XOS::Common::ParseJson('[' + allowedDepth + ']'));
    CHECK(!XOS::Common::WriteJson(XOS::Common::Value("\xff")));
    XOS::Common::Value::Object invalidKey;
    invalidKey.entries_.try_emplace("\xff");
    CHECK(!XOS::Common::WriteJson(XOS::Common::Value(std::move(invalidKey))));

    // Writing a user-constructed tree applies the same depth bound as the parser.
    auto deep  = maximum.GetValue();
    auto outer = XOS::Common::Value(XOS::Common::Value::Array{std::move(deep)});
    CHECK(!XOS::Common::WriteJson(outer));
    auto moved = std::move(outer);
    CHECK(outer.IsNull() && moved.GetArray());

    // Copy assignment retains a nested object's data after its original owner is replaced.
    Value copy;
    copy = root;
    CHECK(copy.GetObject() && *copy.FindScalar<double>("decimal") == -125.0);
    document.GetValue() = Value(std::int64_t{42});
    CHECK(*copy.FindScalar<std::string>("text") == "\xe4\xb8\xad\xf0\x9f\x98\x80\0\n"sv);
    const auto* same = &copy;
    copy             = *same;
    CHECK(copy.Find("z")->GetArray()->size() == 3);
    CHECK(!copy.Find("unknown") && !copy.FindScalar<std::string>("decimal"));
    CHECK(!Value(std::int64_t{42}).GetObject());

    for (const auto invalid :
         {std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
        bool rejected = false;
        try {
            static_cast<void>(Value(invalid));
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        CHECK(rejected);
    }
}

}  // namespace XOS::Common::Tests
