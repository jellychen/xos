/**
 * @file test-enumerator.cc
 * @brief Tests streamed directory traversal, metadata and handle-relative descent.
 */

#include "../../../../common/files/enumerator.h"
#include "../../../../common/files/temporary-directory.h"
#include "../../../../common/diagnostics/check.h"

#include <chrono>
#include <fstream>
#include <set>
#include <string>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#endif

namespace XOS::Common::Tests {
namespace {

/**
 * @brief Write a fixture with a known logical size.
 * @param file Path in the private test directory.
 */
void WriteFixture(const std::filesystem::path& file) {
    std::ofstream stream(file, std::ios::binary);
    stream.write("xyz", 3);
    stream.close();
    CHECK(stream.good());
}

/**
 * @brief Drain a successful enumeration and retain only its distinct relative names.
 * @param cursor Cursor to drain.
 * @param root Root prefix to strip without consulting the filesystem.
 * @return Relative paths reported by the cursor.
 */
std::set<std::filesystem::path> Collect(FileEnumerator& cursor, const std::filesystem::path& root) {
    std::set<std::filesystem::path> observed;
    for (;;) {
        const auto next = cursor.Next();
        CHECK(next);
        const auto& entry = next.GetValue();
        if (!entry) {
            break;
        }
        CHECK(observed.insert(entry->path_.lexically_relative(root)).second);
    }
    const auto end = cursor.Next();
    CHECK(end && !end.GetValue());
    return observed;
}

/**
 * @brief Test metadata, relative display paths, traversal depth and both glob policies.
 * @param base Private workspace for the fixture.
 */
void CheckFilters(const std::filesystem::path& base) {
    using namespace std::chrono_literals;
    const auto root = base / "filters";
    CHECK(std::filesystem::create_directories(root / "group.txt" / "nested"));
    CHECK(std::filesystem::create_directory(root / "other"));
    WriteFixture(root / "a.txt");
    WriteFixture(root / "b.bin");
    WriteFixture(root / "group.txt" / "member.bin");
    WriteFixture(root / "group.txt" / "nested" / "deep.txt");
    WriteFixture(root / "other" / "hidden.txt");
    std::filesystem::last_write_time(
        root / "a.txt", std::filesystem::file_time_type::clock::now() - 12h);

    FileEnumerationOptions options;
    options.types_    = FileEntryType::FILE;
    options.pattern_  = std::filesystem::path("*.txt").native();
    const auto prefix = root / "";
    auto       exact  = FileEnumerator::Open(prefix, options);
    CHECK(exact);
    const auto data = exact.GetValue().Next();
    CHECK(data && data.GetValue());
    const auto& entry = *data.GetValue();
    CHECK(entry.path_ == root / "a.txt" && entry.type_ == FileEntryType::FILE && entry.size_ == 3);
    const auto now = GetSystemTime();
    CHECK(entry.modified_ && *entry.modified_ >= now - 13h && *entry.modified_ <= now - 11h);
    CHECK(Collect(exact.GetValue(), prefix).empty());

    options.types_ = FileEntryType::FILE | FileEntryType::DIRECTORY;
    auto combined  = FileEnumerator::Open(root, options);
    CHECK(combined);
    auto& destination = exact.GetValue();
    destination       = std::move(combined).GetValue();
    CHECK((Collect(destination, root) == std::set<std::filesystem::path>{"a.txt", "group.txt"}));
    options.types_ = FileEntryType::FILE;

    options.recursive_ = true;
    auto matched       = FileEnumerator::Open(root, options);
    CHECK(matched);
    CHECK(
        (Collect(matched.GetValue(), root) ==
         std::set<std::filesystem::path>{
             "a.txt", "group.txt/member.bin", "group.txt/nested/deep.txt"}));

    options.folder_search_ = FileEnumerationOptions::FolderSearch::ALL;
    auto all               = FileEnumerator::Open(root, options);
    CHECK(all);
    CHECK((
        Collect(all.GetValue(), root) ==
        std::set<std::filesystem::path>{"a.txt", "group.txt/nested/deep.txt", "other/hidden.txt"}));

    options.max_depth_ = 1;
    auto bounded       = FileEnumerator::Open(root, options);
    CHECK(bounded);
    CHECK(
        (Collect(bounded.GetValue(), root) ==
         std::set<std::filesystem::path>{"a.txt", "other/hidden.txt"}));
}

/**
 * @brief Check name-only enumeration across multiple native read batches.
 * @param base Private workspace for the fixture.
 */
void CheckNames(const std::filesystem::path& base) {
    const auto root = base / "names";
    CHECK(std::filesystem::create_directory(root));
    for (int index = 100; index < 356; ++index) {
        WriteFixture(root / ("file-" + std::to_string(index) + ".txt"));
    }
    WriteFixture(root / std::filesystem::path(u8"资料.txt"));
    FileEnumerationOptions options;
    options.names_only_ = true;
    options.pattern_    = std::filesystem::path("file-???.txt").native();
    auto opened         = FileEnumerator::Open(root, options);
    CHECK(opened);
    std::set<std::filesystem::path> names;
    for (;;) {
        const auto next = opened.GetValue().Next();
        CHECK(next);
        if (!next.GetValue()) {
            break;
        }
        const auto& item = *next.GetValue();
        CHECK(item.type_ == FileEntryType::UNKNOWN && item.size_ == 0 && !item.modified_);
        CHECK(names.insert(item.path_.filename()).second);
    }
    CHECK(names.size() == 256 && names.contains("file-100.txt") && names.contains("file-355.txt"));

    options.include_parent_ = true;
    options.pattern_.clear();
    auto withParent = FileEnumerator::Open(root, options);
    CHECK(withParent);
    const auto allNames = Collect(withParent.GetValue(), root);
    CHECK(
        allNames.contains("..") && !allNames.contains(".") &&
        allNames.contains(std::filesystem::path(u8"资料.txt")));
}

/**
 * @brief Ensure an opened root remains the traversal anchor even if its displayed path changes.
 * @param base Private workspace for the fixture.
 */
void CheckHandleAnchor(const std::filesystem::path& base) {
    const auto root = base / "anchored";
    CHECK(std::filesystem::create_directories(root / "child"));
    WriteFixture(root / "child" / "original");
    FileEnumerationOptions options;
    options.recursive_ = true;
    auto opened        = FileEnumerator::Open(root, options);
    CHECK(opened);
    auto       cursor = std::move(opened).GetValue();
    const auto moved  = opened.GetValue().Next();
    CHECK(moved && !moved.GetValue());
    const auto first = cursor.Next();
    CHECK(first && first.GetValue() && first.GetValue()->path_ == root / "child");

    // From here on the path spelling denotes another tree, but the root handle is still live.
    std::filesystem::rename(root, base / "renamed");
    CHECK(std::filesystem::create_directories(root / "child"));
    WriteFixture(root / "child" / "replacement");
    CHECK((Collect(cursor, root) == std::set<std::filesystem::path>{"child/original"}));
}

/**
 * @brief Check loss of a pending child and ensure a directory link cannot introduce a cycle.
 * @param base Private workspace for the fixture.
 */
void CheckChangesAndLinks(const std::filesystem::path& base) {
    const auto root = base / "changing";
    CHECK(std::filesystem::create_directories(root / "child"));
    FileEnumerationOptions options;
    options.recursive_    = true;
    auto strict           = FileEnumerator::Open(root, options);
    options.error_policy_ = FileEnumerationOptions::ErrorPolicy::SKIP;
    auto tolerant         = FileEnumerator::Open(root, options);
    CHECK(strict && tolerant);
    const auto firstStrict   = strict.GetValue().Next();
    const auto firstTolerant = tolerant.GetValue().Next();
    CHECK(firstStrict && firstStrict.GetValue() && firstTolerant && firstTolerant.GetValue());
    CHECK(std::filesystem::remove(root / "child"));
    const auto terminal = strict.GetValue().Next();
    const auto repeated = strict.GetValue().Next();
    CHECK(!terminal && terminal.GetError() == std::errc::no_such_file_or_directory);
    CHECK(!repeated && repeated.GetError() == terminal.GetError());
    CHECK(Collect(tolerant.GetValue(), root).empty());

    CHECK(std::filesystem::create_directory(root / "child"));
    std::error_code error;
    std::filesystem::create_directory_symlink(root, root / "child" / "loop", error);
#ifdef _WIN32
    // A standard Windows account can lack the permission required to create a fixture link.
    if (error == std::errc::permission_denied || error == std::errc::operation_not_supported ||
        (error.category() == std::system_category() &&
         (error.value() == ERROR_PRIVILEGE_NOT_HELD || error.value() == ERROR_INVALID_FUNCTION))) {
        return;
    }
#endif
    CHECK(!error);
    options.types_ = FileEntryType::LINK;
    auto links     = FileEnumerator::Open(root, options);
    CHECK(links);
    const auto link = links.GetValue().Next();
    CHECK(
        link && link.GetValue() && link.GetValue()->type_ == FileEntryType::LINK &&
        link.GetValue()->path_ == root / "child" / "loop");
    CHECK(Collect(links.GetValue(), root).empty());

    options.types_        = FileEntryType::ALL;
    options.error_policy_ = FileEnumerationOptions::ErrorPolicy::STOP;
    auto race             = FileEnumerator::Open(root, options);
    CHECK(race);
    const auto observed = race.GetValue().Next();
    CHECK(
        observed && observed.GetValue() && observed.GetValue()->type_ == FileEntryType::DIRECTORY);
    const auto outside = base / "outside";
    std::filesystem::rename(root / "child", outside);
    WriteFixture(outside / "must-not-appear");
    std::filesystem::create_directory_symlink(outside, root / "child");
    const auto redirected = race.GetValue().Next();
    CHECK(
        !redirected && (redirected.GetError() == std::errc::not_a_directory ||
                        redirected.GetError() == std::errc::too_many_symbolic_link_levels));
}

}  // namespace

/**
 * @brief Run enumeration regression groups and check invalid starting arguments.
 */
void TestFileEnumerator() {
    const auto temporary = TemporaryDirectory::Create();
    CHECK(temporary);
    const auto& root    = temporary.GetValue().Path();
    const auto  missing = FileEnumerator::Open(root / "absent");
    CHECK(!missing && missing.GetError() == std::errc::no_such_file_or_directory);
    WriteFixture(root / "regular");
    const auto regular = FileEnumerator::Open(root / "regular");
    CHECK(!regular && regular.GetError() == std::errc::not_a_directory);
    const auto empty = FileEnumerator::Open({});
    CHECK(!empty && empty.GetError() == std::errc::invalid_argument);
#ifdef __ANDROID__
    const auto contentUri = FileEnumerator::Open("content://test.invalid/documents");
    CHECK(!contentUri && contentUri.GetError() == std::errc::operation_not_supported);
#endif
    FileEnumerationOptions invalid;
    invalid.names_only_ = true;
    invalid.recursive_  = true;
    CHECK(!FileEnumerator::Open(root, invalid));
    CheckFilters(root);
    CheckNames(root);
    CheckHandleAnchor(root);
    CheckChangesAndLinks(root);
}

}  // namespace XOS::Common::Tests
