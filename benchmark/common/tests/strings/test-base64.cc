/**
 * @file test-base64.cc
 * @brief Exercises Common's strings contracts.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/strings/base64.h"
#include "../equal-bytes.h"

#include <array>
#include <string_view>

using namespace std::string_view_literals;

namespace XOS::Common::Tests {

/**
 * @brief Verify canonical padded and URL-safe encoding with strict output bounds.
 */
void TestBase64() {
    using XOS::Common::Base64Alphabet;
    using XOS::Common::Base64Error;
    // These lengths exercise both possible padding widths plus complete groups.
    constexpr std::array kEncoding{
        ""sv, "Zg=="sv, "Zm8="sv, "Zm9v"sv, "Zm9vYg=="sv, "Zm9vYmE="sv, "Zm9vYmFy"sv};
    constexpr auto kText = "foobar"sv;
    for (std::size_t count = 0; count < kEncoding.size(); ++count) {
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(kText.data());
        CHECK(XOS::Common::EncodeBase64(std::span(bytes, count)) == kEncoding[count]);
        const auto decoded = XOS::Common::DecodeBase64(kEncoding[count], count);
        CHECK(decoded && decoded.GetValue().size() == count);
        if (count != 0) {
            CHECK(
                std::string_view(reinterpret_cast<const char*>(decoded.GetValue().data()), count) ==
                kText.substr(0, count));
        }
    }
    constexpr std::array<std::uint8_t, 2> kBytes{0xfb, 0xff};
    CHECK(XOS::Common::EncodeBase64(kBytes) == "+/8=");
    CHECK(XOS::Common::EncodeBase64(kBytes, Base64Alphabet::URL_SAFE) == "-_8");
    const auto url = XOS::Common::DecodeBase64("-_8", 2, Base64Alphabet::URL_SAFE);
    CHECK(url && EqualBytes(url.GetValue(), kBytes));
    CHECK(XOS::Common::DecodeBase64("Zm9v", 2).GetError() == Base64Error::OUTPUT_TOO_LARGE);
    constexpr std::array kInvalid{"Zg"sv, "===="sv, "Zh=="sv, "Zg="sv, "Zg=Z"sv, "Z 0="sv};
    for (const auto text : kInvalid) {
        CHECK(XOS::Common::DecodeBase64(text, 10).GetError() == Base64Error::INVALID_ENCODING);
    }
    CHECK(!XOS::Common::DecodeBase64("-_8=", 10, Base64Alphabet::URL_SAFE));
    CHECK(
        XOS::Common::DecodeBase64("Z", 10, Base64Alphabet::URL_SAFE).GetError() ==
        Base64Error::INVALID_ENCODING);
    CHECK(!XOS::Common::DecodeBase64("Zm9=", 10));
    CHECK(!XOS::Common::DecodeBase64("-_9", 10, Base64Alphabet::URL_SAFE));
    CHECK(!XOS::Common::DecodeBase64("+/8", 10, Base64Alphabet::URL_SAFE));
    CHECK(!XOS::Common::DecodeBase64("-_8=", 10, Base64Alphabet::STANDARD));
    CHECK(!XOS::Common::DecodeBase64("Zg\0="sv, 10));
    CHECK(!XOS::Common::DecodeBase64("Zg\xff="sv, 10));

    // Cover every byte, complete groups, and both tails on a mixed-alphabet payload.
    std::array<std::uint8_t, 259> payload{};
    for (std::size_t i = 0; i < payload.size(); ++i) {
        payload[i] = static_cast<std::uint8_t>(i);
    }
    for (const auto alphabet : {Base64Alphabet::STANDARD, Base64Alphabet::URL_SAFE}) {
        for (const std::size_t length : {256u, 257u, 258u, 259u}) {
            const auto input   = std::span(payload).first(length);
            const auto encoded = XOS::Common::EncodeBase64(input, alphabet);
            const auto decoded = XOS::Common::DecodeBase64(encoded, length, alphabet);
            CHECK(decoded && EqualBytes(decoded.GetValue(), input));
            const auto bounded = XOS::Common::DecodeBase64(encoded, length - 1, alphabet);
            CHECK(!bounded && bounded.GetError() == Base64Error::OUTPUT_TOO_LARGE);
        }
    }
}

}  // namespace XOS::Common::Tests
