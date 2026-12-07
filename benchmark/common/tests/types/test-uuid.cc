/**
 * @file test-uuid.cc
 * @brief Checks UUID wire order, version and variant bits, and canonical text conversion.
 */

#include "../../../../common/types/uuid.h"
#include "../../../../common/diagnostics/check.h"

#include <array>

namespace XOS::Common::Tests {

/**
 * @brief Check the RFC version 4 example and strict parsing in both text encodings.
 */
void TestUuid() {
    constexpr UUID::Bytes kExample{
        0x91,
        0x91,
        0x08,
        0xf7,
        0x52,
        0xd1,
        0x33,
        0x20,
        0x5b,
        0xac,
        0xf8,
        0x47,
        0xdb,
        0x41,
        0x48,
        0xa8};
    constexpr UUID             kVersionFour = UUID::FormatRandomDataAsV4(kExample);
    constexpr std::string_view kText        = "919108f7-52d1-4320-9bac-f847db4148a8";
    static_assert(UUID{}.IsNil() && UUID{} < kVersionFour);
    static_assert(kVersionFour.GetBytes()[6] == 0x43 && kVersionFour.GetBytes()[8] == 0x9b);
    CHECK(kVersionFour.AsLowercaseString() == kText);

    std::array<char, UUID::text_length_ + 2> buffer{};
    kVersionFour.WriteLowercase(std::span(buffer).subspan<1, UUID::text_length_>());
    CHECK((std::string_view(buffer.data() + 1, UUID::text_length_) == kText));
    CHECK(buffer.front() == '\0' && buffer.back() == '\0');
    const auto nil   = UUID::ParseLowercase("00000000-0000-0000-0000-000000000000");
    const auto mixed = UUID::ParseCaseInsensitive("919108F7-52d1-4320-9bAc-F847Db4148A8");
    const auto wide  = UUID::ParseCaseInsensitive(u"919108F7-52d1-4320-9bAc-F847Db4148A8");
    CHECK(nil && nil.GetValue().IsNil());
    CHECK(mixed && mixed.GetValue() == kVersionFour);
    CHECK(wide && wide.GetValue() == kVersionFour);
    CHECK(UUID::ParseLowercase(u"919108f7-52d1-4320-9bac-f847db4148a8"));
    CHECK(!UUID::ParseLowercase(u"919108F7-52d1-4320-9bac-f847db4148a8"));
    CHECK(!UUID::ParseLowercase("919108F7-52d1-4320-9bac-f847db4148a8"));
    CHECK(!UUID::ParseCaseInsensitive("919108f7_52d1-4320-9bac-f847db4148a8"));
    CHECK(!UUID::ParseCaseInsensitive("919108f7-52d1-4320-9bac-f847db4148ag"));
    CHECK(!UUID::ParseCaseInsensitive("919108f7-52d1-4320-9bac-f847db4148a8g"));
    CHECK(!UUID::ParseCaseInsensitive(u"919108\uFF467-52d1-4320-9bac-f847db4148a8"));
    CHECK(!UUID::ParseCaseInsensitive(std::string_view(
        "919108\0"
        "7-52d1-4320-9bac-f847db4148a8",
        UUID::text_length_)));

    const auto random = UUID::GenerateRandomV4();
#if defined(_WIN32) || defined(__APPLE__) || defined(__linux__) || defined(__FreeBSD__) || \
    defined(__OpenBSD__) || defined(__NetBSD__) || defined(__DragonFly__)
    CHECK(random);
    const auto other = UUID::GenerateRandomV4();
    CHECK(other && random.GetValue() != other.GetValue());
    const auto& bytes = random.GetValue().GetBytes();
    CHECK((bytes[6] >> 4) == 4 && (bytes[8] >> 6) == 2);
    const auto roundTrip = UUID::ParseLowercase(random.GetValue().AsLowercaseString());
    CHECK(roundTrip && roundTrip.GetValue() == random.GetValue());
#else
    CHECK(!random && random.GetError() == std::errc::operation_not_supported);
#endif
}

}  // namespace XOS::Common::Tests
