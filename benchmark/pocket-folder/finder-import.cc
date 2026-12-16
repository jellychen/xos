/**
 * @file finder-import.cc
 * @brief Measure the real Finder drop worker without using a mounted drive or the UI.
 */

#include <app/pocket-folder/platform/finder-import.h>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>
#include <vector>
#include <fcntl.h>
#include <unistd.h>

namespace {

using namespace XOS;
using Strata::Dev::Status;
using Clock = std::chrono::steady_clock;
using Path  = std::filesystem::path;

/**
 * @brief Make failed checks observable even when xmake runs a release build.
 * @param operation Stage in the current import.
 * @param status First failed engine result.
 * @return Always false to end the trial.
 */
bool Failure(const char* operation, Status status = Status::IO_ERROR) {
    std::fprintf(
        stderr, "import stage=%s status=%d errno=%d\n", operation, static_cast<int>(status), errno);
    return false;
}

/**
 * @brief Create a fresh volume and verify the entire import after reopening it.
 * @param root Private test directory.
 * @param files Local source files, already staged outside the timer.
 * @param data Expected bytes in file-name order.
 * @param round Independent trial number.
 * @param tree Import the containing directory instead of selecting all files.
 * @return True after the content, storage and close checks pass.
 */
bool Import(
    const Path&                     root,
    const std::vector<Path>&        files,
    const std::vector<std::string>& data,
    int                             round,
    bool                            tree) {
    const auto              backing = root / ((tree ? "tree-" : "files-") + std::to_string(round));
    const std::vector<Path> folder{root / "source"};
    Strata::Dev::WorkspaceVolume catalog;
    Strata::Dev::Workspace       workspace;
    if (catalog.Open(backing) != Status::SUCCESS ||
        catalog.CreateWorkspace("work") != Status::SUCCESS ||
        workspace.Open(catalog, "work") != Status::SUCCESS) {
        return Failure("create");
    }

    const auto start  = Clock::now();
    const auto result = PocketFolder::Platform::ImportFinderItems(
        workspace, "/", tree ? folder : files, backing, {});
    const auto end = Clock::now();
    if (result != Status::SUCCESS) {
        return Failure(tree ? "folder" : "selection", result);
    }
    if (const auto status = workspace.Flush(); status != Status::SUCCESS) {
        return Failure("flush", status);
    }
    const auto sync = Clock::now();
    if (workspace.Shutdown() != Status::SUCCESS || catalog.Shutdown() != Status::SUCCESS) {
        return Failure("shutdown");
    }

    /*
     * Shutdown permanently closes a workspace handle. Verify through fresh
     * owners so no read can be served from the importing session.
     */
    Strata::Dev::WorkspaceVolume reopened;
    Strata::Dev::Workspace       reader;
    if (const auto status = reopened.Open(backing); status != Status::SUCCESS) {
        return Failure("reopen volume", status);
    }
    if (const auto status = reader.Open(reopened, "work"); status != Status::SUCCESS) {
        return Failure("reopen workspace", status);
    }
    std::vector<unsigned char> bytes;
    for (std::size_t i = 0; i < data.size(); ++i) {
        const auto path   = (tree ? "/source/" : "/") + std::to_string(i);
        const auto status = reader.ReadFile(path, bytes);
        if (status != Status::SUCCESS || bytes.size() != data[i].size() ||
            std::memcmp(bytes.data(), data[i].data(), bytes.size())) {
            std::fprintf(stderr, "path=%s size=%zu\n", path.c_str(), bytes.size());
            return Failure("read", status);
        }
    }
    if (reader.VerifyStorage() != Status::SUCCESS || reader.Shutdown() != Status::SUCCESS ||
        reopened.Shutdown() != Status::SUCCESS) {
        return Failure("verify");
    }

    using Milliseconds = std::chrono::duration<double, std::milli>;
    std::printf(
        "%s,%d,%zu,%zu,%.3f,%.3f,%.3f,%.2f,pass\n",
        tree ? "folder" : "selection",
        round,
        data.size(),
        data.front().size(),
        Milliseconds(end - start).count(),
        Milliseconds(sync - end).count(),
        Milliseconds(sync - start).count(),
        data.size() / std::chrono::duration<double>(sync - start).count());
    return true;
}

/**
 * @brief Reuse the mount-copy payload and rotate the two kinds of Finder selections.
 * @param root Unique directory on the local host.
 * @return True after all trials complete.
 */
bool Run(const Path& root) {
    std::error_code error;
    if (!std::filesystem::create_directory(root / "source", error)) {
        return Failure("mkdir");
    }
    std::mt19937             generator(6318);
    std::vector<std::string> data(1000, std::string(4096, '\0'));
    std::vector<Path>        files;
    files.reserve(data.size());
    for (auto& body : data) {
        for (char& byte : body) {
            byte = static_cast<char>(generator());
        }
        files.push_back(root / "source" / std::to_string(files.size()));
        const int fd = open(files.back().c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600);
        if (fd < 0) {
            return Failure("open");
        }
        const auto count = write(fd, body.data(), body.size());
        if (close(fd) || count != static_cast<ssize_t>(body.size())) {
            return Failure("stage");
        }
    }
    std::puts("selection,round,files,bytes_each,import_ms,flush_ms,total_ms,files_per_s,verified");
    for (int round = 1; round <= 3; ++round) {
        if (!Import(root, files, data, round, round % 2 != 0) ||
            !Import(root, files, data, round, round % 2 == 0)) {
            return false;
        }
    }
    return true;
}

}

/**
 * @brief Restrict source files, containers and cleanup to a private temporary directory.
 * @return Zero after verification and cleanup.
 */
int main() {
    char directory[] = "/private/tmp/pocket-import-XXXXXXXX";
    if (!mkdtemp(directory)) {
        return 1;
    }
    const bool      ok = Run(directory);
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    return ok && !error ? 0 : 1;
}
