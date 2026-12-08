/**
 * @file test-file-transfer.cc
 * @brief Exercises repeated file transfers, precise progress and atomic-write failure handling.
 */

#include "../../../../common/files/file.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/files/atomic-file-writer.h"
#include "../../../../common/files/mapped-file.h"
#include "../../../../common/files/temporary-directory.h"
#include "../../../../common/files/util.h"
#include "../../../../common/memory/shared-memory-region.h"
#include "../../../../common/process/process.h"
#include "../equal-bytes.h"
#include "../run-tests.h"

#include <array>
#include <chrono>
#include <iterator>
#include <limits>
#include <string_view>

#ifndef _WIN32
#include <csignal>
#include <sys/resource.h>
#endif

namespace XOS::Common::Tests {
namespace {

/**
 * @brief Small payload that includes an embedded zero byte.
 */
constexpr std::array<std::uint8_t, 5> kPayload{3, 0, 8, 13, 21};

/**
 * @brief Check partial EOF, exact completion and logical and positioned transfer behavior.
 * @param path Scratch file to create.
 */
void CheckTransfers(const std::filesystem::path& path) {
    auto opened = File::Open(path, {FileAccess::READ_WRITE, FileDisposition::CREATE_EXCLUSIVE});
    CHECK(opened);
    auto& file = opened.GetValue();
    CHECK(file.WriteBestEffort(kPayload).IsComplete(kPayload.size()));
    CHECK(file.Seek(File::Origin::CURRENT, 0).GetValue() == kPayload.size());

    std::array<std::uint8_t, 9> output;
    output.fill(255);
    const auto shortRead = file.ReadAtBestEffort(0, output);
    CHECK(shortRead.bytes_ == kPayload.size() && !shortRead.error_);
    CHECK(!shortRead.IsComplete(output.size()));
    CHECK(EqualBytes(std::span(output).first(kPayload.size()), kPayload));
    CHECK(output[kPayload.size()] == 255 && output.back() == 255);
    CHECK(file.Seek(File::Origin::CURRENT, 0).GetValue() == kPayload.size());

    constexpr std::array<std::uint8_t, 1> kPatch{34};
    CHECK(file.WriteAtBestEffort(2, kPatch).IsComplete(kPatch.size()));
    CHECK(file.Seek(File::Origin::CURRENT, 0).GetValue() == kPayload.size());
    CHECK(file.Seek(File::Origin::BEGIN, 2).GetValue() == 2);
    const auto exactRead = file.ReadBestEffort(std::span(output).first(3));
    CHECK(exactRead.IsComplete(3) && output[0] == kPatch[0]);
    CHECK(file.Seek(File::Origin::CURRENT, 0).GetValue() == kPayload.size());

    const auto eof = file.ReadBestEffort(output);
    CHECK(!eof.error_ && eof.bytes_ == 0);
    CHECK(file.ReadBestEffort({}).IsComplete(0) && file.WriteBestEffort({}).IsComplete(0));

    constexpr auto kMaxOffset = std::numeric_limits<std::int64_t>::max();
    CHECK(file.Seek(File::Origin::BEGIN, kMaxOffset - 1).GetValue() == kMaxOffset - 1);
    const auto overflow = file.WriteBestEffort(kPayload);
    CHECK(overflow.bytes_ == 0 && overflow.error_ == std::errc::value_too_large);
    CHECK(file.Seek(File::Origin::CURRENT, 0).GetValue() == kMaxOffset - 1);
    CHECK(file.GetLength().GetValue() == kPayload.size());
    const auto negative = file.ReadAtBestEffort(-1, output);
    CHECK(negative.bytes_ == 0 && negative.error_ == std::errc::invalid_argument);
    const auto far = file.ReadAtBestEffort(kMaxOffset - 1, output);
    CHECK(far.bytes_ == 0 && far.error_ == std::errc::value_too_large);

    CHECK(!file.Close());
    const auto closed = file.ReadBestEffort({});
    CHECK(!closed.IsComplete(0) && closed.error_ == std::errc::bad_file_descriptor);
}

/**
 * @brief Check that repeated append writes use kernel append and reject positioned writes.
 * @param path Scratch file to create.
 */
void CheckAppendTransfers(const std::filesystem::path& path) {
    auto opened = File::Open(path, {FileAccess::APPEND, FileDisposition::CREATE_EXCLUSIVE});
    if (!opened && opened.GetError() == std::errc::operation_not_supported) {
        return;
    }
    CHECK(opened);
    auto&      file       = opened.GetValue();
    const auto positioned = file.WriteAtBestEffort(0, kPayload);
    CHECK(positioned.bytes_ == 0 && positioned.error_ == std::errc::operation_not_supported);
    CHECK(file.WriteBestEffort(kPayload).IsComplete(kPayload.size()));
    CHECK(file.WriteBestEffort(kPayload).IsComplete(kPayload.size()));
    const auto bytes = ReadFile(path, kPayload.size() * 2);
    CHECK(bytes && bytes.GetValue().size() == kPayload.size() * 2);
    const std::span appended(bytes.GetValue());
    CHECK(EqualBytes(appended.first(kPayload.size()), kPayload));
    CHECK(EqualBytes(appended.last(kPayload.size()), kPayload));
}

/**
 * @brief Verify that failed publication preserves the destination and removes staging entries.
 * @param root Private directory where the test creates the destination.
 */
void CheckAtomicPublication(const std::filesystem::path& root) {
    const auto parent      = root / "atomic-publication";
    const auto destination = parent / "destination-directory";
    CHECK(std::filesystem::create_directory(parent));
    CHECK(std::filesystem::create_directory(destination));
    CHECK(WriteFileAtomically(destination / "keep", kPayload));
    {
        auto writer = AtomicFileWriter::Open(destination);
        CHECK(writer);
        auto& staging = writer.GetValue();
        CHECK(staging.Publish() == std::errc::operation_not_permitted);
        CHECK(!staging.Write(kPayload) && !staging.Flush());
        CHECK(staging.Flush() == std::errc::bad_file_descriptor);
        CHECK(staging.Write(kPayload) == std::errc::bad_file_descriptor);
        CHECK(staging.Publish());
    }
    CHECK(!WriteFileAtomically(destination, kPayload));
    CHECK(!WriteFileAtomically({}, kPayload));
    const auto kept = ReadFile(destination / "keep", kPayload.size());
    CHECK(kept && EqualBytes(kept.GetValue(), kPayload));
    CHECK(std::distance(std::filesystem::directory_iterator(parent), {}) == 1);
}

}  // namespace

#ifndef _WIN32
/**
 * @brief Exercise the native file-size limit and verify the reported progress on failure.
 * @param directory Native scratch directory passed as a program argument.
 * @return Zero after observing the partial transfer and atomic replacement failure.
 */
int RunFileTransferLimitChild(const char* directory) {
    constexpr auto kLimit = 17;
#ifdef __NetBSD__
    // NetBSD checks the entire request against RLIMIT_FSIZE before calling the filesystem.
    constexpr auto kSequentialProgress = 0;
    constexpr auto kPositionedProgress = 0;
#else
    constexpr auto kSequentialProgress = kLimit;
    constexpr auto kPositionedProgress = kLimit - 5;
#endif
    struct rlimit limits{};
    CHECK(getrlimit(RLIMIT_FSIZE, &limits) == 0);
    CHECK(limits.rlim_max == RLIM_INFINITY || limits.rlim_max >= kLimit);
    limits.rlim_cur = kLimit;
    CHECK(std::signal(SIGXFSZ, SIG_IGN) != SIG_ERR && setrlimit(RLIMIT_FSIZE, &limits) == 0);

    const std::filesystem::path root(directory);
    const auto                  path = root / "partial-write";
    auto opened = File::Open(path, {FileAccess::READ_WRITE, FileDisposition::CREATE_EXCLUSIVE});
    CHECK(opened);
    auto&                        file = opened.GetValue();
    std::array<std::uint8_t, 32> input;
    input.fill(73);
    const auto sequential = file.WriteBestEffort(input);
    CHECK(!sequential.IsComplete(input.size()) && sequential.bytes_ == kSequentialProgress);
    CHECK(sequential.error_ == std::errc::file_too_large);
    CHECK(file.Seek(File::Origin::CURRENT, 0).GetValue() == kSequentialProgress);
    CHECK(file.GetLength().GetValue() == kSequentialProgress);

    CHECK(!file.SetLength(0) && file.Seek(File::Origin::BEGIN, 3).GetValue() == 3);
    const auto positioned = file.WriteAtBestEffort(5, input);
    CHECK(positioned.bytes_ == kPositionedProgress && positioned.error_ == sequential.error_);
    CHECK(file.Seek(File::Origin::CURRENT, 0).GetValue() == 3);
    const auto written = ReadFile(path, kLimit);
    CHECK(written);
    if constexpr (kPositionedProgress == 0) {
        CHECK(written.GetValue().empty());
    } else {
        CHECK(written.GetValue().size() == kLimit);
        CHECK(EqualBytes(
            std::span(written.GetValue()).subspan(5), std::span(input).first(kPositionedProgress)));
    }

    const auto destination = root / "atomic-original";
    const auto replacement = WriteFileAtomically(destination, input);
    CHECK(!replacement && replacement.GetError() == sequential.error_);
    {
        auto writer = AtomicFileWriter::Open(destination);
        CHECK(writer);
        auto& staging = writer.GetValue();
        CHECK(staging.Write(input) == sequential.error_);
        CHECK(staging.Write(kPayload) == sequential.error_);
        CHECK(staging.Flush() == sequential.error_);
        CHECK(staging.Publish() == std::errc::operation_not_permitted);
    }
    const auto original = ReadFile(destination, kPayload.size());
    CHECK(original && EqualBytes(original.GetValue(), kPayload));

    // A disjoint mapping must report a growth failure before exposing any bytes.
    auto mappingSource = File::Open(destination, {FileAccess::READ_WRITE});
    CHECK(mappingSource);
    const auto extent = MappedFile::Map(
        std::move(mappingSource).GetValue(),
        {kLimit + 1, 4},
        MappedFile::Access::READ_WRITE_EXTEND);
    CHECK(!extent && extent.GetError() == std::errc::file_too_large);
    const auto afterMapping = ReadFile(destination, kPayload.size());
    CHECK(afterMapping && EqualBytes(afterMapping.GetValue(), kPayload));

    // A region that cannot reserve its backing length must leave the staging directory empty.
    const auto staging = root / "shared-memory-staging";
    CHECK(std::filesystem::create_directory(staging));
    const auto region = SharedMemoryRegion::Create(kLimit + 1, staging);
    CHECK(!region && region.GetError() == std::errc::file_too_large);
    CHECK(std::filesystem::is_empty(staging));
    return 0;
}
#endif

/**
 * @brief Run regular file transfer tests and native partial-write regression when available.
 * @param argvZero Program name used to start the test harness.
 */
void TestFileTransfer(const char* argvZero) {
    const auto temporary = TemporaryDirectory::Create();
    CHECK(temporary);
    const auto& root = temporary.GetValue().Path();
    CheckTransfers(root / "transfer");
    CheckAppendTransfers(root / "transfer-append");
    CheckAtomicPublication(root);
#ifdef _WIN32
    static_cast<void>(argvZero);
#else
    CHECK(WriteFileAtomically(root / "atomic-original", kPayload));
    const std::array<std::string_view, 2> args{"--file-transfer-limit-child", root.native()};
    auto                                  child = Process::Launch(ExecutablePath(argvZero), args);
    if (!child && child.GetError() == std::errc::operation_not_supported) {
        return;
    }
    CHECK(child);
    const auto status = child.GetValue().WaitUntil(Deadline::After(std::chrono::seconds(5)));
    CHECK(
        status && status.GetValue().kind_ == Process::ExitKind::EXITED &&
        status.GetValue().code_ == 0);
#endif
}

}  // namespace XOS::Common::Tests
