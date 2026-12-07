/**
 * @file test-files.cc
 * @brief Exercises Common's files contracts.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/files/util.h"
#include "../../../../common/files/mapped-file.h"
#include "../../../../common/files/temporary-directory.h"
#include "../../../../common/functional/scope-exit.h"
#include "../../../../common/time/deadline.h"
#include "../../../../common/types/uuid.h"
#include "../equal-bytes.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <fstream>
#include <functional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#ifdef __ANDROID__
#include <unistd.h>
#elif !defined(_WIN32)
#include <sys/stat.h>
#endif

using namespace std::string_view_literals;

namespace XOS::Common::Tests {

#if defined(__linux__) && !defined(__ANDROID__) && !defined(__OHOS__)
namespace {

/**
 * @brief Exercise a readable sysfs attribute whose reported size is larger than its text.
 */
void CheckVirtualFileRead() {
    const std::filesystem::path attribute("/sys/kernel/uevent_seqnum");
    constexpr std::size_t       kLimit = 64;
    std::error_code             error;
    const auto                  reported = std::filesystem::file_size(attribute, error);
    if (error || reported <= kLimit) {
        return;
    }

    std::ifstream reference(attribute);
    std::string   line;
    if (!std::getline(reference, line)) {
        return;
    }
    CHECK(!line.empty() && line.size() < kLimit);
    const auto read = ReadFile(attribute, kLimit);
    CHECK(read && !read.GetValue().empty() && read.GetValue().size() <= kLimit);
    CHECK(read.GetValue().back() == '\n');
    const auto zero = ReadFile(attribute, 0);
    CHECK(!zero && zero.GetError() == std::errc::file_too_large);
}

}  // namespace
#endif

/**
 * @brief Check bounded binary reads and non-regular input handling.
 */
void TestFiles() {
#if defined(__linux__) && !defined(__ANDROID__) && !defined(__OHOS__)
    CheckVirtualFileRead();
#endif
    // Use a dedicated temporary directory and clean it up on ordinary scope exit.
    const auto ticks = XOS::Common::Deadline::Clock::now().time_since_epoch().count();
    const auto directory =
        std::filesystem::temp_directory_path() / ("nxr-common-" + std::to_string(ticks));
    CHECK(std::filesystem::create_directory(directory));
    const XOS::Common::ScopeExit cleanup([&]() noexcept {
        std::error_code ignored;
        std::filesystem::remove_all(directory, ignored);
    });

    const auto                file = directory / std::filesystem::path(u8"\u6570\u636e.bin");
    std::vector<std::uint8_t> expected(33 * 1024);
    for (std::size_t index = 0; index < expected.size(); ++index) {
        expected[index] = static_cast<std::uint8_t>(index);
    }
    {
        std::ofstream stream(file, std::ios::binary);
        stream.write(
            reinterpret_cast<const char*>(expected.data()),
            static_cast<std::streamsize>(expected.size()));
        CHECK(stream.good());
    }
    const auto bytes = XOS::Common::ReadFile(file, expected.size());
    CHECK(bytes && bytes.GetValue() == expected);
    const auto tooLarge = XOS::Common::ReadFile(file, expected.size() - 1);
    CHECK(!tooLarge && tooLarge.GetError() == std::errc::file_too_large);
    const auto missing = XOS::Common::ReadFile(directory / "missing", 1);
    CHECK(!missing && missing.GetError() == std::errc::no_such_file_or_directory);
    const auto isDirectory = XOS::Common::ReadFile(directory, 1);
    CHECK(!isDirectory && isDirectory.GetError() == std::errc::is_a_directory);
    CHECK(!XOS::Common::IsValidFilePath(std::filesystem::path(std::string("bad\0name"sv))));
    CHECK(!XOS::Common::ReadFile({}, 1));

    const auto empty = directory / "empty";
    {
        const std::ofstream stream(empty, std::ios::binary);
        CHECK(stream.good());
    }
    const auto zeroBytes = XOS::Common::ReadFile(empty, 0);
    CHECK(zeroBytes && zeroBytes.GetValue().empty());
#ifndef _WIN32
    // A FIFO with no writer must fail promptly and a symbolic link to a file must work.
#ifdef __ANDROID__
    // Android's shell and app sandboxes can forbid creating named FIFOs on writable volumes.
    int ends[2];
    CHECK(pipe(ends) == 0);
    CHECK(close(ends[1]) == 0);
    const ScopeExit closeReader([reader = ends[0]]() noexcept { close(reader); });
    const auto      fifoPath = std::filesystem::path("/proc/self/fd") / std::to_string(ends[0]);
#else
    const auto fifoPath = directory / "pipe";
    CHECK(mkfifo(fifoPath.c_str(), 0600) == 0);
#endif
    const auto fifo = XOS::Common::ReadFile(fifoPath, 1);
    CHECK(!fifo && fifo.GetError() == std::errc::invalid_argument);
    const auto link = directory / "link";
    std::filesystem::create_symlink(file, link);
    CHECK(XOS::Common::ReadFile(link, expected.size()).GetValue() == expected);
#endif
    // Mapping retains the file's bytes without allocating another payload buffer.
    {
        auto mapped = MappedFile::Open(file, expected.size());
        CHECK(mapped && EqualBytes(mapped.GetValue().Bytes(), expected));
        auto moved = std::move(mapped).GetValue();
        CHECK(mapped.GetValue().Bytes().empty() && moved.Bytes().data());
    }
    const auto shortMapping = MappedFile::Open(file, expected.size() - 1);
    CHECK(!shortMapping && shortMapping.GetError() == std::errc::file_too_large);
    CHECK(MappedFile::Open(empty, 0).GetValue().Bytes().empty());

    // The destination is published only once all bytes are ready.
    constexpr std::array<std::uint8_t, 4> kReplacement{0x11, 0, 0xaa, 0xff};
    CHECK(WriteFileAtomically(file, kReplacement));
    CHECK(EqualBytes(ReadFile(file, kReplacement.size()).GetValue(), kReplacement));
    CHECK(!WriteFileAtomically(directory / "missing-parent" / "file", kReplacement));
    CHECK(WriteFileAtomically(file, {}));
    CHECK(ReadFile(file, 0).GetValue().empty());

    // Racing writers must publish complete payloads while readers hold an opened snapshot.
    const std::vector<std::uint8_t> firstVersion(20 * 1024, 0x44);
    const std::vector<std::uint8_t> secondVersion(firstVersion.size(), 0x55);
    CHECK(WriteFileAtomically(file, firstVersion));
    std::atomic<unsigned int> completed = 0;
    const auto                publish   = [&](const std::vector<std::uint8_t>& version) {
        for (unsigned int write = 0; write < 8; ++write) {
            CHECK(WriteFileAtomically(file, version));
        }
        completed.fetch_add(1, std::memory_order_release);
    };
#ifndef _WIN32
    // POSIX guarantees the replacement of a file even while a reader holds an open descriptor.
    {
        std::thread     first(publish, std::cref(firstVersion));
        const ScopeExit joinFirst([&first]() noexcept { first.join(); });
        std::thread     second(publish, std::cref(secondVersion));
        const ScopeExit joinSecond([&second]() noexcept { second.join(); });
        do {
            const auto snapshot = ReadFile(file, firstVersion.size());
            CHECK(
                snapshot &&
                (snapshot.GetValue() == firstVersion || snapshot.GetValue() == secondVersion));
        } while (completed.load(std::memory_order_acquire) != 2);
    }
#else
    publish(secondVersion);
#endif

    // A moved temporary directory cleans up its entire subtree through the final owner.
    std::filesystem::path temporary;
    {
        auto staged = TemporaryDirectory::Create(directory);
        CHECK(staged);
        auto owned = std::move(staged).GetValue();
        temporary  = owned.Path();
        CHECK(std::filesystem::is_directory(temporary) && staged.GetValue().Path().empty());
        const auto                 name    = temporary.filename().string();
        constexpr std::string_view kPrefix = ".nxr-tmp-";
        CHECK(name.starts_with(kPrefix));
        const auto suffix = UUID::ParseLowercase(std::string_view(name).substr(kPrefix.size()));
        CHECK(suffix);
        const auto& bytes = suffix.GetValue().GetBytes();
        CHECK((bytes[6] >> 4) == 4 && (bytes[8] >> 6) == 2);
        CHECK(WriteFileAtomically(temporary / "child", kReplacement));
    }
    CHECK(!std::filesystem::exists(temporary));
}

}  // namespace XOS::Common::Tests
