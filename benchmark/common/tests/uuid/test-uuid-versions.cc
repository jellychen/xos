/**
 * @file test-uuid-versions.cc
 * @brief Verifies UUID representations and RFC 9562 generation families.
 */

#include "../../../../common/uuid/uuid.h"
#include "../../../../common/diagnostics/check.h"

#include <chrono>
#include <unordered_set>

namespace XOS::Common::Tests {
namespace {

/**
 * @brief Verify RFC namespace digests for ordinary names and block boundaries.
 */
void CheckNamedIds() {
    CHECK(
        Uuid3(kUuidNamespaceDns, "www.widgets.com").AsLowercaseString() ==
        "3d813cbb-47fb-32ba-91df-831e1593ac29");
    CHECK(
        Uuid5(kUuidNamespaceDns, "www.widgets.com").AsLowercaseString() ==
        "21f7f8de-8051-5b89-8680-0195ef798b6a");
    const std::string boundary(48, 'x');
    const std::string multiBlock(103, 'x');
    CHECK(
        Uuid3(kUuidNamespaceDns, boundary).AsLowercaseString() ==
        "0ab17325-9505-3328-9d17-eff4a7e95f21");
    CHECK(
        Uuid5(kUuidNamespaceDns, boundary).AsLowercaseString() ==
        "83993b6c-dea9-55ca-be5b-9989c85943fc");
    CHECK(
        Uuid3(kUuidNamespaceDns, multiBlock).AsLowercaseString() ==
        "4ecd45a3-43b8-3e2b-a61e-1cfffdc0c518");
    CHECK(
        Uuid5(kUuidNamespaceDns, multiBlock).AsLowercaseString() ==
        "69b5a616-6ae8-5c37-8b46-37d527314c4d");

    // Hash an empty payload, a final block that needs a second padding block, and full payload
    // blocks.
    const std::string extraPadding(104, 'x');
    const std::string fullBlocks(112, 'x');
    CHECK(
        Uuid3(kUuidNamespaceDns, "").AsLowercaseString() == "c87ee674-4ddc-3efe-a74e-dfe25da5d7b3");
    CHECK(
        Uuid5(kUuidNamespaceDns, "").AsLowercaseString() == "4ebd0208-8328-5d69-8c44-ec50939c0967");
    CHECK(
        Uuid3(kUuidNamespaceDns, extraPadding).AsLowercaseString() ==
        "b8a61313-7683-3917-8433-6a4fb82ab9b9");
    CHECK(
        Uuid5(kUuidNamespaceDns, extraPadding).AsLowercaseString() ==
        "c917ca2c-8395-5e00-8f28-a898d41a4b8d");
    CHECK(
        Uuid3(kUuidNamespaceDns, fullBlocks).AsLowercaseString() ==
        "c895aa10-1fd4-3cd5-95ce-f5e7e8a202f7");
    CHECK(
        Uuid5(kUuidNamespaceDns, fullBlocks).AsLowercaseString() ==
        "0243b19e-8bd4-5b57-95a2-1fcacc3142a0");
}

/**
 * @brief Verify random UUID layouts and automatic node and clock selection.
 */
void CheckAutomaticIds() {
    const auto v4 = Uuid4();
    if (!v4 && v4.GetError() == std::errc::operation_not_supported) {
        return;
    }
    CHECK(
        v4 && v4.GetValue().GetVersion() == 4 &&
        v4.GetValue().GetVariant() == UuidVariant::RFC_9562);
    const auto v1 = Uuid1();
    const auto v6 = Uuid6();
    CHECK(v1 && v6 && v1.GetValue().GetVersion() == 1 && v6.GetValue().GetVersion() == 6);
    CHECK(v1.GetValue().GetFields().node_ == v6.GetValue().GetFields().node_);
    const auto automatic = Uuid8({}, 0x1234, {});
    CHECK(automatic && automatic.GetValue().GetVersion() == 8);
}

/**
 * @brief Verify sortable UUID layouts and explicitly supplied field packing.
 */
void CheckTimedIds() {
    constexpr std::uint64_t kNode = 0x102030405060ULL;
    const auto              v1    = Uuid1(kNode, 0x1abc);
    const auto              v6    = Uuid6(kNode, 0x1abc);
    CHECK(v1 && v6 && v1.GetValue().GetVersion() == 1 && v6.GetValue().GetVersion() == 6);
    CHECK(v1.GetValue().GetFields().node_ == kNode && v6.GetValue().GetFields().node_ == kNode);
    CHECK(v1.GetValue().GetClockSequence() == 0x1abc && v6.GetValue().GetClockSequence() == 0x1abc);
    CHECK(v1.GetValue().GetTime() < v6.GetValue().GetTime());

    const auto custom = Uuid8(0x12345678, 0x9abcdef0, 0x11223344);
    CHECK(
        custom && custom.GetValue().AsLowercaseString() == "00001234-5678-8ef0-8000-000011223344");
    const auto node = GetUuidNode();
    if (node) {
        CHECK(node.GetValue() == GetUuidNode().GetValue() && node.GetValue() >> 48 == 0);
    }
    const auto first = Uuid7();
    if (!first && first.GetError() == std::errc::operation_not_supported) {
        return;
    }
    CHECK(first && first.GetValue().GetVersion() == 7 && first.GetValue().GetTime());
    UUID previous = first.GetValue();
    for (unsigned index = 0; index < 64; ++index) {
        const auto next = Uuid7();
        CHECK(next && next.GetValue() > previous);
        previous = next.GetValue();
    }
}

}  // namespace

/**
 * @brief Verify generalized UUID representations and generator versions.
 */
void TestUuidVersions() {
    const auto compact = UUID::Parse("12345678123456781234567812345678");
    CHECK(compact && compact.GetValue().AsHex() == "12345678123456781234567812345678");
    const auto value = compact.GetValue();
    CHECK(UUID::Parse("{12345678-1234-5678-1234-567812345678}").GetValue() == value);
    CHECK(UUID::Parse("uuid:12345678123456781234567812345678").GetValue() == value);
    CHECK(UUID::Parse(value.AsUrn()).GetValue() == value);
    CHECK(UUID::FromBytesLE(value.GetBytesLE()) == value);
    CHECK(UUID::FromFields(value.GetFields()).GetValue() == value);
    const auto [high, low] = value.GetInteger();
    CHECK(UUID::FromInteger(high, low) == value);
    CHECK(UUID::FromInteger(high, low).GetBytes() == value.GetBytes());
    CHECK((UUID::FromInteger(high, low) <=> value) == std::strong_ordering::equal);
    CHECK(value.GetSafety() == SafeUuid::UNKNOWN);
    const std::unordered_set<UUID> keys{value, kNilUuid};
    CHECK(keys.contains(UUID::Parse(value.AsUrn()).GetValue()));
    CHECK(UUID::Parse(value.AsHex(), 7).GetValue().GetVersion() == 7);
    CHECK(!value.WithVersion(9) && !UUID::Parse("invalid"));
    CHECK(!UUID::Parse("1234567812345678123456781234567"));
    CHECK(!UUID::Parse("123456781234567812345678123456789"));
    auto fields  = value.GetFields();
    fields.node_ = std::uint64_t{1} << 48;
    CHECK(UUID::FromFields(fields).GetError() == std::errc::invalid_argument);
    CHECK(value.GetVariant() == UuidVariant::RESERVED_NCS && !value.GetVersion());
    auto microsoft = value.GetBytes();
    microsoft[8]   = 0xc0;
    CHECK(UUID(microsoft).GetVariant() == UuidVariant::RESERVED_MICROSOFT);
    const auto versionFour = value.WithVersion(4);
    CHECK(versionFour && !versionFour.GetValue().GetTime());
    CHECK(kNilUuid.IsNil() && kMaxUuid.GetVariant() == UuidVariant::RESERVED_FUTURE);
    CheckNamedIds();
    CheckTimedIds();
    CheckAutomaticIds();
}

}  // namespace XOS::Common::Tests
