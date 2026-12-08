/**
 * @file test-file.cc
 * @brief Exercises regular-file ownership, cursors, access modes and native append semantics.
 */

#include "../../../../common/files/file.h"
#include "../../../../common/files/temporary-directory.h"
#include "../../../../common/files/util.h"
#include "../../../../common/diagnostics/check.h"
#include "../equal-bytes.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <ctime>
#include <limits>
#include <thread>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace XOS::Common::Tests {
namespace {

/**
 * @brief Check an owned or duplicated file handle does not leak across execution of a child.
 * @param handle Borrowed native handle.
 */
void CheckNoInheritance(File::Native handle) {
#ifdef _WIN32
    DWORD flags = 0;
    CHECK(GetHandleInformation(reinterpret_cast<HANDLE>(handle), &flags));
    CHECK((flags & HANDLE_FLAG_INHERIT) == 0);
#else
    const auto flags = fcntl(static_cast<int>(handle), F_GETFD);
    CHECK(flags >= 0 && (flags & FD_CLOEXEC) != 0);
#endif
}

/**
 * @brief Test current and explicit offsets, resize behavior, and arithmetic boundaries.
 * @param root Temporary directory for the regular-file fixture.
 */
void CheckPositionedIo(const std::filesystem::path& root) {
    const auto path = root / std::filesystem::path(u8"数据.dat");
    auto opened     = File::Open(path, {FileAccess::READ_WRITE, FileDisposition::CREATE_EXCLUSIVE});
    CHECK(opened);
    auto file = std::move(opened).GetValue();
    CheckNoInheritance(file.GetNativeHandle());
    CHECK(!opened.GetValue());
    CHECK(file.GetLength().GetValue() == 0);

    constexpr std::array<std::uint8_t, 6> kSeed{11, 22, 33, 44, 55, 66};
    constexpr std::array<std::uint8_t, 2> kPatch{0x83, 0};
    std::array<std::uint8_t, 4>           output{};
    CHECK(file.Write(kSeed).GetValue() == kSeed.size());
    CHECK(file.Seek(File::Origin::BEGIN, 1).GetValue() == 1);
    CHECK(file.WriteAt(4, kPatch).GetValue() == kPatch.size());
    CHECK(file.ReadAt(4, output).GetValue() == 2);
    CHECK(EqualBytes(std::span(output).first(2), kPatch));
    CHECK(file.Read(std::span(output).first(2)).GetValue() == 2);
    CHECK(output[0] == 22 && output[1] == 33);
    CHECK(file.Seek(File::Origin::CURRENT, 0).GetValue() == 3);
    CHECK(file.Seek(File::Origin::END, -1).GetValue() == 5);
    CHECK(!file.Seek(File::Origin::CURRENT, -6));
    CHECK(file.Seek(File::Origin::CURRENT, 0).GetValue() == 5);

    CHECK(!file.SetLength(12));
    CHECK(file.ReadAt(8, output).GetValue() == output.size());
    CHECK((output == std::array<std::uint8_t, 4>{}));
    CHECK(!file.SetLength(4));
    CHECK(file.GetLength().GetValue() == 4 && file.Read(output).GetValue() == 0);
    CHECK(file.Seek(File::Origin::CURRENT, 0).GetValue() == 5);
    CHECK(file.Write({}).GetValue() == 0 && file.ReadAt(0, {}).GetValue() == 0);
    CHECK(!file.Flush());

    constexpr auto kLimit   = std::numeric_limits<std::int64_t>::max();
    const auto     negative = file.ReadAt(-1, output);
    const auto     tooFar   = file.WriteAt(kLimit, kPatch);
    CHECK(!negative && negative.GetError() == std::errc::invalid_argument);
    CHECK(!tooFar && tooFar.GetError() == std::errc::value_too_large);
    CHECK(file.Seek(File::Origin::BEGIN, kLimit).GetValue() == kLimit);
    const auto seekOverflow = file.Seek(File::Origin::CURRENT, 1);
    CHECK(!seekOverflow && seekOverflow.GetError() == std::errc::value_too_large);
    CHECK(file.Seek(File::Origin::CURRENT, 0).GetValue() == kLimit);
    // If a native offset were truncated to 32 bits, this would read bytes inside the fixture.
    const auto beyond = file.ReadAt((std::int64_t{1} << 32) + 2, output);
    CHECK(beyond && beyond.GetValue() == 0);
}

/**
 * @brief Check duplicate independence and native-handle transfer after changing the file path.
 * @param root Temporary directory for the ownership fixture.
 */
void CheckOwnership(const std::filesystem::path& root) {
    const auto                            path = root / "original";
    constexpr std::array<std::uint8_t, 3> kData{1, 2, 3};
    CHECK(WriteFileAtomically(path, kData));
    auto opened = File::Open(path);
    CHECK(opened);
    auto file = std::move(opened).GetValue();
    CHECK(file.Seek(File::Origin::BEGIN, 1).GetValue() == 1);
    std::filesystem::rename(path, root / "renamed");
    auto copied = file.Duplicate();
    CHECK(copied);
    CheckNoInheritance(copied.GetValue().GetNativeHandle());
    CHECK(copied.GetValue().GetNativeHandle() != file.GetNativeHandle());
    std::array<std::uint8_t, 1> original{}, duplicate{};
    CHECK(copied.GetValue().Read(duplicate).GetValue() == 1 && duplicate[0] == 2);
    CHECK(file.Read(original).GetValue() == 1 && original[0] == 2);
    CHECK(!file.Close() && !file.Close());
    const auto closed = file.Read(original);
    CHECK(!closed && closed.GetError() == std::errc::bad_file_descriptor);
    constexpr auto kClosed = std::errc::bad_file_descriptor;
    CHECK(file.Duplicate().GetError() == kClosed);
    CHECK(file.ReadAt(0, original).GetError() == kClosed);
    CHECK(file.Write(kData).GetError() == kClosed);
    CHECK(file.WriteAt(0, kData).GetError() == kClosed);
    CHECK(file.Seek(File::Origin::BEGIN, 0).GetError() == kClosed);
    CHECK(file.GetLength().GetError() == kClosed);
    CHECK(file.GetInfo().GetError() == kClosed);
    CHECK(file.SetLength(0) == kClosed && file.Flush() == kClosed);

    auto       owner  = std::move(copied).GetValue();
    const auto handle = owner.TakeNativeHandle();
    CHECK(handle != File::invalid_handle_ && !owner && !copied.GetValue());
#ifdef _WIN32
    CHECK(CloseHandle(reinterpret_cast<HANDLE>(handle)));
#else
    CHECK(close(static_cast<int>(handle)) == 0);
#endif
}

/**
 * @brief Verify handle-based metadata and opt-in attribute writes after replacing the path.
 * @param root Temporary directory for timestamp and rename fixtures.
 */
void CheckMetadata(const std::filesystem::path& root) {
    using namespace std::chrono;

    const auto                            path    = root / "metadata";
    const auto                            renamed = root / "metadata-renamed";
    constexpr std::array<std::uint8_t, 5> kBytes{1, 2, 3, 4, 5};
    constexpr FileTime kAccessed = sys_days{year{2030} / January / 1} + microseconds{123456};
    constexpr FileTime kModified = sys_days{year{2031} / January / 1} + microseconds{654321};
    CHECK(WriteFileAtomically(path, kBytes));

    auto readOnly = File::Open(path);
    CHECK(readOnly);
    CHECK(readOnly.GetValue().SetTimes(kAccessed, kModified) == std::errc::bad_file_descriptor);
    const auto initial = readOnly.GetValue().GetInfo();
    CHECK(initial && initial.GetValue().size_ == kBytes.size());

    auto attributes = File::Open(path, {.write_attributes_ = true});
    CHECK(attributes);
    std::filesystem::rename(path, renamed);
    CHECK(WriteFileAtomically(path, {}));
    auto duplicate = attributes.GetValue().Duplicate();
    CHECK(duplicate);
    File moved;
    moved                = std::move(duplicate).GetValue();
    const auto stillOpen = attributes.GetValue().GetInfo();
    CHECK(stillOpen && stillOpen.GetValue().size_ == kBytes.size());
    CHECK(!moved.Write(kBytes));
    CHECK(moved.Seek(File::Origin::BEGIN, 3).GetValue() == 3);

    const auto updated = moved.SetTimes(kAccessed, kModified);
    if (updated == std::errc::operation_not_supported) {
        return;
    }
    CHECK(!updated);
    CHECK(moved.Seek(File::Origin::CURRENT, 0).GetValue() == 3);
    const auto info = readOnly.GetValue().GetInfo();
    CHECK(info && info.GetValue().size_ == kBytes.size());
    CHECK(info.GetValue().last_accessed_ && info.GetValue().last_modified_);
    // Filesystems may record at a coarser resolution than the interface.
    CHECK(abs(*info.GetValue().last_accessed_ - kAccessed) < seconds{2});
    CHECK(abs(*info.GetValue().last_modified_ - kModified) < seconds{2});
    CHECK(info.GetValue().creation_time_ == initial.GetValue().creation_time_);

    const auto replacement = File::Open(path);
    CHECK(replacement && replacement.GetValue().GetInfo().GetValue().size_ == 0);
#ifdef _WIN32
    CHECK(moved.SetTimes(kAccessed, FileTime::min()) == std::errc::value_too_large);
#else
    if constexpr (sizeof(std::time_t) < sizeof(std::int64_t)) {
        CHECK(moved.SetTimes(kAccessed, FileTime::max()) == std::errc::value_too_large);
    }
#endif
    CHECK(moved.GetInfo().GetValue().last_accessed_ == info.GetValue().last_accessed_);
    CHECK(!moved.Close());
    const auto closed = moved.GetInfo();
    CHECK(!closed && closed.GetError() == std::errc::bad_file_descriptor);
}

/**
 * @brief Check open modes, final-component resolution and access restrictions.
 * @param root Temporary directory for mode fixtures.
 */
void CheckModes(const std::filesystem::path& root) {
    const auto                            path = root / "modes";
    constexpr std::array<std::uint8_t, 1> kData{42};
    const auto missing = File::Open(path, {FileAccess::WRITE, FileDisposition::OPEN_TRUNCATED});
    CHECK(!missing && missing.GetError() == std::errc::no_such_file_or_directory);
    {
        auto created = File::Open(path, {FileAccess::WRITE, FileDisposition::OPEN_OR_CREATE});
        CHECK(created && created.GetValue().Write(kData).GetValue() == kData.size());
    }
    const auto exists = File::Open(path, {FileAccess::WRITE, FileDisposition::CREATE_EXCLUSIVE});
    CHECK(!exists && exists.GetError() == std::errc::file_exists);
    const auto invalid = File::Open(path, {FileAccess::READ, FileDisposition::OPEN_TRUNCATED});
    CHECK(!invalid && invalid.GetError() == std::errc::invalid_argument);
    CHECK(
        File::Open(path, {FileAccess::READ, static_cast<FileDisposition>(255)}).GetError() ==
        std::errc::invalid_argument);
    CHECK(
        File::Open(path, {static_cast<FileAccess>(255), FileDisposition::OPEN}).GetError() ==
        std::errc::invalid_argument);
    CHECK(File::Open(path, {.delete_on_close_ = true}).GetError() == std::errc::invalid_argument);
    const auto existing = File::Open(path, {FileAccess::READ, FileDisposition::OPEN_OR_CREATE});
    CHECK(existing && existing.GetValue().GetLength().GetValue() == 1);
    auto dir = File::Open(root);
    CHECK(!dir && dir.GetError() == std::errc::is_a_directory);
    CHECK(existing.GetValue().SetLength(0) == std::errc::bad_file_descriptor);
    CHECK(existing.GetValue().Flush() == std::errc::bad_file_descriptor);
    const auto noWrite = existing.GetValue().WriteAt(0, kData);
    CHECK(!noWrite && noWrite.GetError() == std::errc::bad_file_descriptor);

#ifndef _WIN32
    const auto link = root / "link";
    std::filesystem::create_symlink(path, link);
    const auto refused =
        File::Open(link, {FileAccess::WRITE, FileDisposition::OPEN_TRUNCATED, true});
    CHECK(!refused && refused.GetError() == std::errc::too_many_symbolic_link_levels);
    CHECK(File::Open(link).GetValue().GetLength().GetValue() == 1);
#endif
    const auto truncated = File::Open(path, {FileAccess::WRITE, FileDisposition::OPEN_TRUNCATED});
    CHECK(truncated && truncated.GetValue().GetLength().GetValue() == 0);
    const auto created =
        File::Open(root / "new", {FileAccess::READ_WRITE, FileDisposition::CREATE_OR_TRUNCATE});
    CHECK(created && created.GetValue().GetLength().GetValue() == 0);
    CHECK(created.GetValue().SetLength(-1) == std::errc::invalid_argument);

    const auto ephemeral   = root / "delete-on-close";
    auto       privateFile = File::Open(
        ephemeral,
        {.access_          = FileAccess::READ_WRITE,
               .disposition_     = FileDisposition::CREATE_EXCLUSIVE,
               .delete_on_close_ = true});
#ifdef _WIN32
    CHECK(privateFile && privateFile.GetValue().Write(kData).GetValue() == kData.size());
    CHECK(!privateFile.GetValue().Close() && !std::filesystem::exists(ephemeral));
#else
    CHECK(!privateFile && privateFile.GetError() == std::errc::operation_not_supported);
    CHECK(!std::filesystem::exists(ephemeral));
#endif
#ifdef __ANDROID__
    const auto content = File::Open("content://test.invalid/file");
    CHECK(!content && content.GetError() == std::errc::operation_not_supported);
#endif
}

/**
 * @brief Verify concurrent appenders publish every record without overwriting another one.
 * @param root Temporary directory for the append fixture.
 */
void CheckAppend(const std::filesystem::path& root) {
    const auto path  = root / "append";
    auto       first = File::Open(path, {FileAccess::APPEND, FileDisposition::OPEN_OR_CREATE});
#ifdef _WIN32
    if (GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr) {
        CHECK(!first && first.GetError() == std::errc::operation_not_supported);
        CHECK(!std::filesystem::exists(path));
        return;
    }
#endif
    auto second = File::Open(path, {FileAccess::APPEND, FileDisposition::OPEN});
    CHECK(first && second);
    constexpr std::size_t kRecords    = 32;
    constexpr std::size_t kRecordSize = 31;
    const auto            append      = [](File& file, std::uint8_t marker) {
        std::array<std::uint8_t, kRecordSize> record;
        record.fill(marker);
        for (std::size_t index = 0; index < kRecords; ++index) {
            CHECK(file.Write(record).GetValue() == record.size());
        }
    };
    const auto refused = first.GetValue().WriteAt(0, {});
    CHECK(!refused && refused.GetError() == std::errc::operation_not_supported);
    CHECK(first.GetValue().SetLength(0) == std::errc::operation_not_supported);
    std::thread other([&] { append(second.GetValue(), 2); });
    append(first.GetValue(), 1);
    other.join();
    CHECK(!first.GetValue().Flush());

    constexpr auto kFileSize = 2 * kRecords * kRecordSize;
    const auto     bytes     = ReadFile(path, kFileSize);
    CHECK(bytes && bytes.GetValue().size() == kFileSize);
    const std::span data(bytes.GetValue());
    for (std::size_t offset = 0; offset < data.size(); offset += kRecordSize) {
        const auto record = data.subspan(offset, kRecordSize);
        CHECK(record.front() == 1 || record.front() == 2);
        CHECK(std::all_of(record.begin(), record.end(), [value = record.front()](auto byte) {
            return byte == value;
        }));
    }
    CHECK(std::count(data.begin(), data.end(), 1) == kRecords * kRecordSize);
}

}  // namespace

/**
 * @brief Verify the public regular-file entry points and whole-file integration.
 */
void TestFile() {
    const auto temporary = TemporaryDirectory::Create();
    CHECK(temporary);
    const auto& root = temporary.GetValue().Path();
    CheckPositionedIo(root);
    CheckOwnership(root);
    CheckMetadata(root);
    CheckModes(root);
    CheckAppend(root);
#if defined(__linux__)
    // procfs provides virtual regular files whose stat length is zero even when a read yields data.
    const auto process = ReadFile("/proc/self/cmdline", 4096);
    CHECK(process && !process.GetValue().empty());
    const auto tooSmall = ReadFile("/proc/self/cmdline", 0);
    CHECK(!tooSmall && tooSmall.GetError() == std::errc::file_too_large);
#endif
}

}  // namespace XOS::Common::Tests
