/**
 * @file drive.cc
 * @brief Verify Windows handle behavior against the real engine without a driver.
 */

#include "backend.h"

#include <components/strata/fs/dev-cxx.h>
#include <components/strata/platform/windows/drive.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <random>
#include <thread>

namespace {

using namespace XOS::Strata;
using Platform::Disposition;
using Platform::Drive;

/**
 * @brief Reproduce two editors appending through independent handles.
 * @param drive Mounted handle adapter.
 * @param path Existing regular file to truncate and then populate.
 * @return True for an exact count of complete records with no lost writes.
 */
bool Append(Drive& drive, const std::string& path) {
    bool      folder = false, exists = false;
    const int left  = drive.Open(path, Disposition::OVERWRITE, true, true, folder, exists);
    const int right = drive.Open(path, Disposition::OPEN_IF, true, true, folder, exists);
    if (left < 0 || right < 0 || !exists) {
        return false;
    }
    std::atomic<bool> success{true};
    auto              run = [&](int fd, char value) {
        std::array<char, 16> record;
        record.fill(value);
        for (int i = 0; i < 256; ++i) {
            if (drive.Write(fd, record.data(), record.size(), -1, true, false) != 16) {
                success = false;
                return;
            }
        }
    };
    std::thread worker(run, left, 'a');
    run(right, 'b');
    worker.join();

    std::array<char, 8192> data{};
    if (!success || drive.volume_.Pread(right, data.data(), data.size(), 0) != 8192 ||
        std::count(data.begin(), data.end(), 'a') != 4096 ||
        std::count(data.begin(), data.end(), 'b') != 4096) {
        return false;
    }
    for (int i = 0; i < 8192; i += 16) {
        if (std::count(data.begin() + i, data.begin() + i + 16, data[i]) != 16) {
            return false;
        }
    }
    return drive.volume_.Close(left) == 0 && drive.volume_.Close(right) == 0;
}

#ifndef STRATA_NO_METADATA
/**
 * @brief Flush one file without forcing another workspace's pending writes to disk.
 * @param file Fresh aggregate volume.
 * @return True if a later whole-drive flush drains the second workspace as well.
 */
bool FileFlush(const std::filesystem::path& file) {
    using Dev::Status;
    Dev::WorkspaceVolume catalog;
    Dev::Workspace       left, right;
    Options              options;
    options.metadata_backend_      = MetadataBackend::LOG;
    options.writeback_interval_ms_ = 0;
    if (catalog.Open(file.string()) != Status::SUCCESS ||
        catalog.CreateWorkspace("left", left, options) != Status::SUCCESS ||
        catalog.CreateWorkspace("right", right, options) != Status::SUCCESS) {
        return false;
    }

    Platform::MountTree tree(nullptr);
    if (tree.Bind(catalog) < 0) {
        return false;
    }
    Drive     drive(tree);
    bool      folder = false, existed = false;
    const int first = drive.Open("/left/test", Disposition::CREATE, true, true, folder, existed);
    const int other = drive.Open("/right/test", Disposition::CREATE, true, true, folder, existed);
    std::int64_t bytes = 0;
    if (first < 0 || other < 0 || drive.Write(first, "one", 3, 0, false, false) != 3 ||
        drive.Write(other, "two", 3, 0, false, false) != 3 ||
        left.PendingBytes(bytes) != Status::SUCCESS || !bytes || drive.Flush(first) < 0 ||
        left.PendingBytes(bytes) != Status::SUCCESS || bytes ||
        right.PendingBytes(bytes) != Status::SUCCESS || !bytes || drive.Flush() < 0 ||
        right.PendingBytes(bytes) != Status::SUCCESS || bytes) {
        return false;
    }
    drive.Record(ENOSPC);
    return drive.Flush(other) < 0 && errno == ENOSPC && tree.Close(first) == 0 &&
           tree.Close(other) == 0;
}
#endif

/**
 * @brief Save, replace, delete, reopen and roll back a Unicode document.
 * @param file Private, previously unused backing file.
 * @return True after all live and historical bytes have been checked.
 */
bool Exercise(const std::filesystem::path& file) {
    const auto          options = TestOptions();
    Volume              volume;
    Platform::MountTree tree(&volume);
    Drive               drive(tree);
    const std::string   path = "/docs/\xe7\xac\x94\xe8\xae\xb0.txt";
    if (volume.Attach(file, options) < 0) {
        return false;
    }
    bool      directory = true, existed = false;
    const int parent = drive.Open("/docs", Disposition::CREATE, true, false, directory, existed);
    if (parent < 0 || !directory || existed) {
        return false;
    }
    directory = false;
    if (drive.Open("/docs", Disposition::OPEN, false, true, directory, existed) >= 0 ||
        errno != EISDIR ||
        drive.Open(path, Disposition::OVERWRITE, true, true, directory, existed) >= 0 ||
        errno != ENOENT) {
        return false;
    }
    std::int64_t original = 0, revised = 0;
    const int    old = drive.Open(path, Disposition::CREATE, true, true, directory, existed);
    if (old < 0 || existed || drive.Write(old, "abc", 3, 0, false, false) != 3 ||
        drive.Open(path, Disposition::CREATE, true, true, directory, existed) >= 0 ||
        errno != EEXIST || drive.Remove(parent, true, false) == 0 || errno != ENOTEMPTY ||
        drive.Flush() < 0 || volume.CreateSnapshot(original, "before save") < 0) {
        return false;
    }

    /*
     * Keep the old document open through an atomic replace, then deliver
     * cleanup for its stale name after the replacement has been published.
     */
    const int temp = drive.Open("/docs/temp", Disposition::OPEN_IF, true, true, directory, existed);
    Version   info;
    std::array<char, 3> data{};
    if (temp < 0 || existed || drive.Write(temp, "123456", 6, 0, false, false) != 6 ||
        drive.Resize(temp, 65536, true) < 0 || volume.Fstat(temp, info) < 0 || info.size_ != 6 ||
        drive.Resize(temp, 4, false) < 0 || drive.Resize(temp, 3, true) < 0 ||
        drive.Write(temp, "XY", 2, 2, false, true) != 1 ||
        drive.Write(temp, "Z", 1, 9, false, true) != 0 || drive.Move(temp, path, false) == 0 ||
        errno != EEXIST || drive.Move(temp, path, true) < 0 || drive.Remove(old, false, true) < 0 ||
        volume.Pread(old, data.data(), 3, 0) != 3 || std::string_view(data.data(), 3) != "abc" ||
        volume.Close(old) < 0 || volume.Close(temp) < 0 || drive.Flush() < 0 ||
        volume.CreateSnapshot(revised, "after save") < 0 || !Append(drive, path)) {
        return false;
    }

    const int last = drive.Open(path, Disposition::OPEN, false, true, directory, existed);
    if (last < 0 || drive.Move(parent, "/renamed", false) < 0 ||
        drive.Remove(last, false, false) < 0 || drive.Remove(last, false, true) < 0 ||
        volume.Close(last) < 0 || drive.Remove(parent, true, false) < 0 ||
        drive.Remove(parent, true, true) < 0 || volume.Close(parent) < 0 || drive.Flush() < 0 ||
        volume.Shutdown() < 0) {
        return false;
    }

    Volume                     next;
    std::vector<unsigned char> bytes;
    if (next.Attach(file, options) < 0 || next.Stat("/renamed", info) == 0 || errno != ENOENT ||
        next.ReadFileVersion(path, original, bytes, 3) < 0 ||
        bytes != std::vector<unsigned char>{'a', 'b', 'c'} || next.Rollback(revised) < 0 ||
        next.ReadFile(path, bytes) < 0 || bytes != std::vector<unsigned char>{'1', '2', 'X'} ||
        next.VerifyStorage() < 0) {
        return false;
    }

    Platform::MountTree other(&next);
    Drive               errors(other);
    errors.Record(ENOSPC);
    errors.Record(EIO);
    return errors.Flush() < 0 && errno == ENOSPC && next.Shutdown() == 0;
}

}

/**
 * @brief Run the same adapter tests on the host and on Windows.
 * @return Zero only after successful verification and cleanup.
 */
int main() {
    std::error_code error;
    const auto      dir = std::filesystem::temp_directory_path(error) /
                     ("strata-drive-" + std::to_string(std::random_device{}()));
    if (error || !std::filesystem::create_directory(dir, error)) {
        return 1;
    }
    bool ok = Exercise(dir / "work.strata");
#ifndef STRATA_NO_METADATA
    ok = ok && FileFlush(dir / "flush.strata");
#endif
    if (!ok) {
        std::fprintf(stderr, "Drive operation failed with errno %d\n", errno);
    }
    std::filesystem::remove_all(dir, error);
    return ok && !error ? 0 : 1;
}
