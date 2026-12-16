/**
 * @file dev-cxx.cc
 * @brief Exercise only the public object-oriented entry point against private volumes.
 */

#include <components/strata/fs/dev-cxx.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>

namespace {

using namespace XOS::Strata;
using Dev::Status;
using Bytes = std::vector<unsigned char>;

/**
 * @brief Fail immediately at the first incorrect user-visible outcome.
 * @param success Required invariant.
 * @param line Source location of the failed assertion.
 */
void Check(bool success, int line) {
    if (!success) {
        std::fprintf(stderr, "C++ API check failed at %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define STRATA_CHECK(test) Check((test), __LINE__)

/**
 * @brief Exercise buffered writes across page boundaries and checked close.
 * @param workspace Open volume with an existing parent directory.
 * @param expected Caller-owned reference image updated independently.
 */
void WriteLive(Dev::Workspace& workspace, Bytes& expected) {
    Dev::File file(workspace);
    STRATA_CHECK(!file.IsOpen() && file.Open("/docs/a", O_CREAT | O_RDWR) == Status::SUCCESS);
    STRATA_CHECK(file.Open("/other") == Status::BUSY);
    std::size_t count = 0;
    STRATA_CHECK(file.Write(expected, count) == Status::SUCCESS && count == expected.size());
    constexpr std::array<unsigned char, 4> kPatch{9, 0, 7, 6};
    constexpr auto                         kOffset = 65534;
    STRATA_CHECK(file.WriteAt(kOffset, kPatch, count) == Status::SUCCESS && count == kPatch.size());
    std::copy(kPatch.begin(), kPatch.end(), expected.begin() + kOffset);
    std::array<unsigned char, 4> actual{};
    STRATA_CHECK(file.ReadAt(kOffset, actual, count) == Status::SUCCESS && actual == kPatch);
    STRATA_CHECK(file.Sync() == Status::SUCCESS && file.Close() == Status::SUCCESS);
    STRATA_CHECK(!file.IsOpen() && file.Read(actual, count) == Status::NOT_OPEN && !count);
    STRATA_CHECK(file.Close() == Status::SUCCESS);
}

/**
 * @brief Check exact history reads, identity selection, pruning and restart through public APIs.
 * @param root Private directory for one backend and its exported files.
 * @param options New volume options. Reopen uses the original creation settings.
 */
void Example(const std::filesystem::path& root, const Options& options) {
    STRATA_CHECK(std::filesystem::create_directory(root));
    const auto   path = root / "work.strata";
    Bytes        expected(131091, 17), actual;
    std::int64_t limit = 0;
#ifndef STRATA_NO_HISTORY
    std::int64_t first = 0, second = 0, third = 0;
#endif
    {
        Dev::Workspace workspace;
        STRATA_CHECK(workspace.Open(path, options) == Status::SUCCESS);
        STRATA_CHECK(workspace.GetRetention(limit) == Status::SUCCESS);
        STRATA_CHECK(workspace.CreateDirectory("/docs") == Status::SUCCESS);
        WriteLive(workspace, expected);
        STRATA_CHECK(
            workspace.ReadFile("/docs/a", actual) == Status::SUCCESS && actual == expected);
        STRATA_CHECK(workspace.WriteFile("/docs/empty", "") == Status::SUCCESS);
        STRATA_CHECK(
            workspace.ReadFile("/docs/empty", actual) == Status::SUCCESS && actual.empty());
#ifndef STRATA_NO_HISTORY
        STRATA_CHECK(limit == 64 && workspace.SetRetention(0) == Status::INVALID_ARGUMENT);
        STRATA_CHECK(workspace.SetRetention(3) == Status::SUCCESS);
        STRATA_CHECK(
            workspace.CreateVersion(first, "original", "before rename") == Status::SUCCESS);
        STRATA_CHECK(workspace.CreateVersion(second) == Status::NO_CHANGES && !second);
        STRATA_CHECK(workspace.Rename("/docs/a", "/docs/b") == Status::SUCCESS);
        STRATA_CHECK(workspace.Truncate("/docs/b", 65535) == Status::SUCCESS);
        STRATA_CHECK(workspace.CreateVersion(second, "renamed") == Status::SUCCESS);
        STRATA_CHECK(workspace.RemoveFile("/docs/b") == Status::SUCCESS);
        STRATA_CHECK(workspace.WriteFile("/docs/a", "new") == Status::SUCCESS);
        STRATA_CHECK(workspace.CreateVersion(third, "replacement") == Status::SUCCESS);

        /*
         * The same name now identifies a different file. A historical selection
         * resolves the original identity, including its later name after the move.
         */
        const auto               view = workspace.At(first);
        std::vector<std::string> names;
        STRATA_CHECK(view.List("/docs", names) == Status::SUCCESS && names.size() == 2);
        STRATA_CHECK(view.ReadFile("/docs", actual) == Status::IS_DIRECTORY);
        STRATA_CHECK(view.ReadFile("/docs/empty", actual) == Status::SUCCESS && actual.empty());
        STRATA_CHECK(view.ReadFile("/docs/a", actual, 100) == Status::TOO_LARGE && actual.empty());
        STRATA_CHECK(view.ReadFile("/docs/a", actual) == Status::SUCCESS && actual == expected);
        std::vector<FileVersion> history;
        std::vector<Version>     entries;
        STRATA_CHECK(workspace.GetPathHistory("/docs/a", entries) == Status::SUCCESS);
        STRATA_CHECK(entries.size() == 2 && entries.front().identity_ != entries.back().identity_);
        STRATA_CHECK(workspace.GetFileHistory("/docs/a", history) == Status::SUCCESS);
        STRATA_CHECK(history.size() == 1 && history.front().info_.snapshot_ == third);
        STRATA_CHECK(workspace.At(second).GetFileHistory("/docs/a", history) == Status::NOT_FOUND);
        STRATA_CHECK(view.GetFileHistory("/docs/a", history) == Status::SUCCESS);
        STRATA_CHECK(history.size() == 2 && history.front().path_ == "/docs/b");
        STRATA_CHECK(
            history.front().info_.snapshot_ == second && history.back().path_ == "/docs/a");
        std::size_t count = 0;
        Bytes       prefix(65540);
        STRATA_CHECK(workspace.ReadFileVersion(history.front(), prefix, count) == Status::SUCCESS);
        STRATA_CHECK(
            count == 65535 && std::equal(prefix.begin(), prefix.begin() + count, expected.begin()));
        STRATA_CHECK(
            workspace.At(second).Read("/docs/b", prefix, count, 65535) == Status::SUCCESS &&
            !count);
        STRATA_CHECK(view.ExportFile("/docs/a", root / "copy") == Status::SUCCESS);
        STRATA_CHECK(
            workspace.ExportFileVersion(history.back(), root / "copy") == Status::ALREADY_EXISTS);
        std::ifstream copy(root / "copy", std::ios::binary);
        STRATA_CHECK(copy.read(reinterpret_cast<char*>(actual.data()), actual.size()).good());
        STRATA_CHECK(actual == expected && copy.peek() == EOF);
        STRATA_CHECK(
            workspace.ReadFile("/docs/a", actual) == Status::SUCCESS &&
            actual == Bytes({'n', 'e', 'w'}));
        STRATA_CHECK(
            workspace.DiffVersions(first, second, names) == Status::SUCCESS && names.size() == 2);
        STRATA_CHECK(
            workspace.Flush() == Status::SUCCESS && workspace.VerifyStorage() == Status::SUCCESS);
        STRATA_CHECK(workspace.Shutdown() == Status::SUCCESS && workspace.CanExit());
#else
        std::vector<Snapshot> views;
        STRATA_CHECK(limit == 1 && workspace.GetVersions(views) == Status::UNSUPPORTED);
        STRATA_CHECK(workspace.Shutdown() == Status::SUCCESS);
#endif
    }
#ifndef STRATA_NO_HISTORY
    {
        Dev::Workspace reopened;
        STRATA_CHECK(reopened.Open(path, options) == Status::SUCCESS);
        STRATA_CHECK(reopened.GetRetention(limit) == Status::SUCCESS && limit == 3);
        const auto expired = reopened.At(first);
        STRATA_CHECK(reopened.Rollback(first) == Status::SUCCESS);
        STRATA_CHECK(reopened.ReadFile("/docs/a", actual) == Status::SUCCESS && actual == expected);
        STRATA_CHECK(
            reopened.At(third).ReadFile("/docs/a", actual) == Status::SUCCESS &&
            actual.size() == 3);
        STRATA_CHECK(reopened.WriteFile("/docs/a", "branch") == Status::SUCCESS);
        std::int64_t branch = 0;
        STRATA_CHECK(reopened.CreateVersion(branch) == Status::SUCCESS && branch > third);
        std::vector<Snapshot> versions;
        STRATA_CHECK(reopened.GetVersions(versions) == Status::SUCCESS && versions.size() == 3);
        STRATA_CHECK(versions.back().version_ == second);
        STRATA_CHECK(expired.ReadFile("/docs/a", actual) == Status::NOT_FOUND && actual.empty());
        std::vector<FileVersion> history;
        STRATA_CHECK(expired.GetFileHistory("/docs/a", history) == Status::NOT_FOUND);
        STRATA_CHECK(reopened.SetRetention(2) == Status::SUCCESS);
        STRATA_CHECK(
            reopened.TriggerGc() == Status::SUCCESS && reopened.WaitForGc() == Status::SUCCESS);
        STRATA_CHECK(reopened.RequestShutdown() == Status::SUCCESS);
        STRATA_CHECK(reopened.WaitForShutdown() == Status::SUCCESS && reopened.CanExit());
    }
    Dev::Workspace final;
    STRATA_CHECK(final.Open(path, options) == Status::SUCCESS);
    STRATA_CHECK(final.GetRetention(limit) == Status::SUCCESS && limit == 2);
    STRATA_CHECK(final.At(second).ReadFile("/docs/b", actual) == Status::NOT_FOUND);
    STRATA_CHECK(
        final.At(third).ReadFile("/docs/a", actual) == Status::SUCCESS && actual.size() == 3);
    STRATA_CHECK(final.ReadFile("/docs/a", actual) == Status::SUCCESS && actual.size() == 6);
    STRATA_CHECK(final.VerifyStorage() == Status::SUCCESS && final.Shutdown() == Status::SUCCESS);
#endif
}

}

/**
 * @brief Check the shipping configuration and both optional storage policies.
 * @return Zero when each configured backend passes.
 */
int main() {
    auto root = std::filesystem::temp_directory_path() /
                ("strata-cxx-" + std::to_string(std::random_device{}()));
    STRATA_CHECK(std::filesystem::create_directory(root));
    for (auto backend : {MetadataBackend::LOG, MetadataBackend::SQLITE}) {
        if (!SupportsBackend(backend)) {
            Dev::Workspace workspace;
            const auto     path = root / "unavailable";
            STRATA_CHECK(
                workspace.Open(path, Options{.metadata_backend_ = backend}) == Status::UNSUPPORTED);
            STRATA_CHECK(!std::filesystem::exists(path));
        }
    }
    Example(root / "default", {});
#ifndef STRATA_NO_METADATA
    Example(root / "wal", Options{.log_wal_ = true});
#ifndef STRATA_NO_SQLITE
    Example(root / "sqlite", Options{.metadata_backend_ = MetadataBackend::SQLITE});
#endif
#endif
    STRATA_CHECK(std::filesystem::remove_all(root) > 0);
    return 0;
}
