/**
 * @file test-mapped-file.cc
 * @brief Exercises ownership, protection, alignment and persistence of mapped file views.
 */

#include "../../../../common/files/mapped-file.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/files/temporary-directory.h"
#include "../../../../common/files/util.h"
#include "../equal-bytes.h"

#include <algorithm>
#include <array>
#include <limits>
#include <utility>
#include <vector>

namespace XOS::Common::Tests {
namespace {

using Access = MappedFile::Access;

/**
 * @brief Byte offset beyond one allocation granule on the desktop test targets.
 */
constexpr std::size_t kOffset = 64 * 1024 + 3;

/**
 * @brief Open the requested byte range without using the file's logical position.
 * @param path Existing regular file.
 * @param region Exposed byte range.
 * @param access View protection.
 * @return Owning view or a mapping error.
 */
Result<MappedFile, std::error_code>
MapRange(const std::filesystem::path& path, MappedFile::Region region, Access access) {
    const bool shared = access == Access::READ_WRITE || access == Access::READ_WRITE_EXTEND;
    auto       opened = File::Open(path, {shared ? FileAccess::READ_WRITE : FileAccess::READ});
    CHECK(opened);
    return MappedFile::Map(std::move(opened).GetValue(), region, access);
}

/**
 * @brief Reject invalid ranges and verify private writes leave the file intact.
 * @param path Fixture containing 0x5a at every byte.
 * @param size Known length of the fixture.
 */
void CheckPrivateMapping(const std::filesystem::path& path, std::size_t size) {
    auto readonly = MapRange(path, {kOffset, 11}, Access::READ_ONLY);
    CHECK(readonly && readonly.GetValue().Bytes().size() == 11);
    CHECK(readonly.GetValue().WritableBytes().empty());
    CHECK(readonly.GetValue().Flush() == std::errc::operation_not_supported);
    CHECK(readonly.GetValue().Bytes().front() == 0x5a);

    const auto negative = MapRange(path, {-1, 1}, Access::READ_ONLY);
    CHECK(!negative && negative.GetError() == std::errc::invalid_argument);
    const auto beyond = MapRange(path, {static_cast<std::int64_t>(size), 1}, Access::READ_ONLY);
    CHECK(!beyond && beyond.GetError() == std::errc::invalid_argument);
    const auto overflow =
        MapRange(path, {std::numeric_limits<std::int64_t>::max(), 2}, Access::READ_WRITE_EXTEND);
    CHECK(!overflow && overflow.GetError() == std::errc::value_too_large);
    const auto oversized =
        MapRange(path, {1, std::numeric_limits<std::size_t>::max()}, Access::READ_WRITE_EXTEND);
    CHECK(!oversized && oversized.GetError() == std::errc::file_too_large);

    auto readOwner = File::Open(path);
    CHECK(readOwner);
    const auto rejected =
        MappedFile::Map(std::move(readOwner).GetValue(), size, Access::READ_WRITE);
    CHECK(!rejected && rejected.GetError() == std::errc::bad_file_descriptor);
    CHECK(!readOwner.GetValue());

    auto local = MapRange(path, {kOffset, 11}, Access::READ_WRITE_COPY);
    CHECK(local && local.GetValue().WritableBytes().size() == 11);
    local.GetValue().WritableBytes().front() = 0xb7;
    CHECK(local.GetValue().Bytes().front() == 0xb7);
    CHECK(local.GetValue().Flush() == std::errc::operation_not_supported);
    CHECK(readonly.GetValue().Bytes().front() == 0x5a);
    const auto unchanged = ReadFile(path, size);
    CHECK(unchanged && unchanged.GetValue().size() == size);
    CHECK(unchanged.GetValue()[kOffset] == 0x5a);
}

/**
 * @brief Verify shared changes follow the opened file and stop at the view boundaries.
 * @param path Fixture containing 0x5a at every byte.
 * @param size Known length of the fixture.
 */
void CheckSharedMapping(const std::filesystem::path& path, std::size_t size) {
    const auto                            renamed = path.parent_path() / "mapping-renamed";
    constexpr std::array<std::uint8_t, 1> kReplacement{9};
    {
        auto file = File::Open(path, {FileAccess::READ_WRITE});
        CHECK(file);
        std::filesystem::rename(path, renamed);
        CHECK(WriteFileAtomically(path, kReplacement));
        auto mapped = MappedFile::Map(
            std::move(file).GetValue(), MappedFile::Region{kOffset, 777}, Access::READ_WRITE);
        CHECK(mapped && !file.GetValue());
        auto original = std::move(mapped).GetValue();
        auto view     = MappedFile::Open(path, 1, Access::READ_WRITE);
        CHECK(view);
        view.GetValue() = std::move(original);
        CHECK(original.Bytes().empty() && original.WritableBytes().empty());
        const auto range = view.GetValue().WritableBytes();
        CHECK(range.size() == 777);
        range.front() = 21;
        range.back()  = 42;
        CHECK(!view.GetValue().Flush());
    }
    const auto original = ReadFile(renamed, size);
    CHECK(original && original.GetValue().size() == size);
    const auto& bytes = original.GetValue();
    CHECK(bytes[kOffset - 1] == 0x5a && bytes[kOffset] == 21);
    CHECK(bytes[kOffset + 776] == 42 && bytes[kOffset + 777] == 0x5a);
    const auto replacement = ReadFile(path, 1);
    CHECK(replacement && EqualBytes(replacement.GetValue(), kReplacement));
}

/**
 * @brief Verify extending mappings preserve old bytes and expose zero-filled growth.
 * @param path Filename in the temporary test directory.
 */
void CheckExtendingMapping(const std::filesystem::path& path) {
    constexpr std::array<std::uint8_t, 4> kSeed{1, 2, 3, 4};
    CHECK(WriteFileAtomically(path, kSeed));
    {
        auto extending = MapRange(path, {2, 19}, Access::READ_WRITE_EXTEND);
        CHECK(extending);
        const auto bytes = extending.GetValue().WritableBytes();
        CHECK(bytes.size() == 19 && bytes[0] == 3 && bytes[1] == 4);
        CHECK(std::all_of(bytes.begin() + 2, bytes.end(), [](auto value) { return value == 0; }));
        bytes.back() = 17;
        CHECK(!extending.GetValue().Flush());
    }
    {
        auto disjoint = MapRange(path, {kOffset, 37}, Access::READ_WRITE_EXTEND);
        CHECK(disjoint);
        const auto bytes = disjoint.GetValue().WritableBytes();
        CHECK(bytes.size() == 37);
        CHECK(std::all_of(bytes.begin(), bytes.end(), [](auto value) { return value == 0; }));
        bytes.back() = 45;
        CHECK(!disjoint.GetValue().Flush());
    }
    const auto stored = ReadFile(path, kOffset + 37);
    CHECK(stored && stored.GetValue().size() == kOffset + 37);
    const auto& bytes = stored.GetValue();
    CHECK(EqualBytes(std::span(bytes).first(kSeed.size()), kSeed));
    CHECK(bytes[20] == 17 && bytes[kOffset - 1] == 0 && bytes.back() == 45);
}

}  // namespace

/**
 * @brief Run the mapped file regression suite against the host filesystem.
 */
void TestMappedFile() {
    const auto temporary = TemporaryDirectory::Create();
    CHECK(temporary);
    const auto&                     root = temporary.GetValue().Path();
    const auto                      path = root / "mapping";
    const std::vector<std::uint8_t> seed(kOffset + 2048, 0x5a);
    CHECK(WriteFileAtomically(path, seed));

    const auto invalidMode = static_cast<Access>(255);
    CHECK(
        MappedFile::Open(path, seed.size(), invalidMode).GetError() == std::errc::invalid_argument);
    CHECK(
        MappedFile::Open(root / "absent", seed.size()).GetError() ==
        std::errc::no_such_file_or_directory);

    // Whole-file access and an explicit zero-length view preserve the file's size.
    auto bounded = MappedFile::Open(path, seed.size() - 1);
    CHECK(!bounded && bounded.GetError() == std::errc::file_too_large);
    auto atEnd =
        MapRange(path, {static_cast<std::int64_t>(seed.size()), 0}, Access::READ_WRITE_EXTEND);
    CHECK(atEnd && atEnd.GetValue().Bytes().empty());
    auto pastEnd =
        MapRange(path, {static_cast<std::int64_t>(seed.size() + 1), 0}, Access::READ_WRITE_EXTEND);
    CHECK(!pastEnd && pastEnd.GetError() == std::errc::invalid_argument);

    CheckPrivateMapping(path, seed.size());
    CheckSharedMapping(path, seed.size());
    CheckExtendingMapping(root / "extension");

    const auto empty = root / "empty-mapping";
    CHECK(WriteFileAtomically(empty, {}));
    auto writable = MappedFile::Open(empty, 0, Access::READ_WRITE);
    CHECK(writable && writable.GetValue().WritableBytes().empty() && !writable.GetValue().Flush());
    const auto noRegion = MappedFile::Open(empty, 0, Access::READ_WRITE_EXTEND);
    CHECK(!noRegion && noRegion.GetError() == std::errc::invalid_argument);
}

}  // namespace XOS::Common::Tests
