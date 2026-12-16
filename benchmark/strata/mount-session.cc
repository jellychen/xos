/**
 * @file mount-session.cc
 * @brief Opt-in macOS integration test for attach, host I/O, cancellation and remount.
 */

#include <components/strata/fs/dev-cxx.h>
#include <components/strata/platform/mount.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

using namespace XOS::Strata;
using Dev::Status;
using Platform::MountState;

constexpr std::string_view kBefore = "saved on the mounted volume";
constexpr std::string_view kAfter  = "replaced by atomic save";

/**
 * @brief Save and re-read a file through a real host descriptor.
 * @param path Fresh temporary name on the mounted volume.
 * @param text Bytes expected after trimming the temporary suffix.
 * @return True after a checked write, truncate, synchronization and read.
 */
bool Save(const std::filesystem::path& path, std::string_view text) {
    const int fd = open(path.c_str(), O_CREAT | O_EXCL | O_RDWR, 0600);
    if (fd < 0) {
        return false;
    }
    std::array<char, 64> data{};
    const bool ok = write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size()) &&
                    write(fd, "tail", 4) == 4 && ftruncate(fd, text.size()) == 0 &&
                    fsync(fd) == 0 &&
                    pread(fd, data.data(), data.size(), 0) == static_cast<ssize_t>(text.size()) &&
                    std::string_view(data.data(), text.size()) == text;
    return close(fd) == 0 && ok;
}

/**
 * @brief Replace a saved file and remove an unrelated temporary file.
 * @param folder Private test mount directory.
 * @param replace True after publishing the first version.
 * @return True when the host accepted each operation.
 */
bool HostIO(const std::filesystem::path& folder, bool replace) {
    const auto note = folder / "note";
    if (!replace) {
        return Save(note, kBefore);
    }
    const auto draft  = folder / "draft";
    const auto backup = folder / "backup";
    return Save(draft, kAfter) && rename(draft.c_str(), note.c_str()) == 0 &&
           Save(draft, "temporary") && rename(draft.c_str(), backup.c_str()) == 0 &&
           unlink(backup.c_str()) == 0;
}

/**
 * @brief Serve once and request removal during startup or after real host I/O.
 * @param session Reusable, initially idle mount session.
 * @param workspace Open test workspace.
 * @param folder Private test directory.
 * @param early Cancel as soon as startup is observed.
 * @param replace Perform the second save when mounted.
 * @return True after the driver has returned and the host folder is empty.
 */
bool Cycle(
    Platform::MountSession&      session,
    Dev::Workspace&              workspace,
    const std::filesystem::path& folder,
    bool                         early,
    bool                         replace = false) {
    std::atomic<bool> done{false};
    Status            outcome = Status::NOT_OPEN;
    int               error   = 0;
    std::thread       server([&] {
        outcome = session.Mount();
        error   = outcome == Status::SUCCESS ? 0 : errno;
        done.store(true, std::memory_order_release);
    });

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(45);
    bool       checked  = false;
    bool       starting = false;
    while (!done.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline) {
        const auto state = session.State();
        if (early && state != MountState::IDLE) {
            starting = state == MountState::STARTING;
            checked  = true;
            break;
        }
        if (state == MountState::MOUNTED) {
            const auto backend = session.Backend();
            std::fprintf(
                stderr,
                "driver=%s\n",
                backend == Platform::MountBackend::FSKIT ? "FSKit" : "NFSv3");
            checked = (backend == Platform::MountBackend::FSKIT ||
                       backend == Platform::MountBackend::NFS_V3) &&
                      workspace.RequestShutdown() == Status::BUSY &&
                      session.Mount() == Status::BUSY && HostIO(folder, replace);
            break;
        }
        std::this_thread::yield();
    }

    /*
     * Do not force-unmount a busy host. Retry while the foreground loop is live.
     */
    bool requested = false;
    while (!done.load(std::memory_order_acquire)) {
        const auto status = session.Unmount();
        if (status == Status::SUCCESS) {
            requested = true;
            break;
        }
        if (status != Status::BUSY && status != Status::NOT_FOUND) {
            std::fprintf(stderr, "Host rejected unmount, errno %d\n", errno);
            checked = false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    server.join();

    std::error_code ec;
    const bool ok = checked && requested && outcome == Status::SUCCESS &&
                    session.Backend() == Platform::MountBackend::NONE &&
                    session.State() == MountState::IDLE && session.Unmount() == Status::NOT_FOUND &&
                    std::filesystem::is_empty(folder, ec);
    std::fprintf(
        stderr,
        "early=%d starting=%d requested=%d outcome=%d errno=%d verified=%d\n",
        early,
        starting,
        requested,
        static_cast<int>(outcome),
        error,
        ok);
    return ok;
}

/**
 * @brief Reuse the same session and verify bytes with a new owner after shutdown.
 * @param root Newly created private scratch directory.
 * @return True after the committed bytes have survived the full lifecycle.
 */
bool Exercise(const std::filesystem::path& root) {
    const auto      file   = root / "volume";
    const auto      folder = root / "mount";
    std::error_code ec;
    Options         options;
    options.metadata_batch_size_ = 1;
    Dev::Workspace workspace;
    if (!std::filesystem::create_directory(folder, ec) ||
        workspace.Open(file, options) != Status::SUCCESS) {
        return false;
    }

    Platform::MountSession initial(workspace, folder.string());
    std::int64_t           before = 0, after = 0;
    Dev::Workspace         resumed;
    if (!Cycle(initial, workspace, folder, false) ||
        workspace.CreateVersion(before, "initial") != Status::SUCCESS ||
        workspace.Shutdown() != Status::SUCCESS || resumed.Open(file, options) != Status::SUCCESS) {
        return false;
    }

    Platform::MountSession session(resumed, folder.string());
    for (unsigned i = 0; i < 8; ++i) {
        if (!Cycle(session, resumed, folder, true)) {
            return false;
        }
    }
    if (!Cycle(session, resumed, folder, false, true) ||
        resumed.CreateVersion(after, "edited") != Status::SUCCESS ||
        resumed.Shutdown() != Status::SUCCESS) {
        return false;
    }

    Volume                     reopened;
    std::vector<unsigned char> data;
    const auto                 matches = [&](std::string_view text) {
        return data.size() == text.size() && std::equal(data.begin(), data.end(), text.begin());
    };
    return reopened.Attach(file, options) == 0 && reopened.ReadFile("/note", data) == 0 &&
           matches(kAfter) && reopened.ReadFile("/draft", data) < 0 && errno == ENOENT &&
           reopened.ReadFile("/backup", data) < 0 && errno == ENOENT &&
           reopened.ReadFileVersion("/note", before, data) == 0 && matches(kBefore) &&
           reopened.Rollback(before) == 0 && reopened.ReadFile("/note", data) == 0 &&
           matches(kBefore) && reopened.ReadFileVersion("/note", after, data) == 0 &&
           matches(kAfter) && reopened.Rollback(after) == 0 &&
           reopened.ReadFile("/note", data) == 0 && matches(kAfter) &&
           reopened.VerifyStorage() == 0 && reopened.Shutdown() == 0;
}

#if !defined(STRATA_NO_METADATA) && !defined(STRATA_NO_HISTORY)
/**
 * @brief Mount two independent filesystems from one host file at the same time.
 * @param root Private scratch directory with one existing empty mount point.
 * @return True after independent host writes, rename and orderly releases.
 */
bool Simultaneous(const std::filesystem::path& root) {
    Dev::WorkspaceVolume volume;
    Dev::Workspace       left, right;
    std::error_code      ec;
    const auto           a = root / "mount", b = root / "second";
    if (!std::filesystem::create_directory(b, ec) ||
        volume.Open(root / "multi") != Status::SUCCESS ||
        volume.CreateWorkspace("left", left) != Status::SUCCESS ||
        volume.CreateWorkspace("right", right) != Status::SUCCESS) {
        return false;
    }
    Platform::MountSession first(left, a.string()), second(right, b.string());
    std::atomic<bool>      endedA{false}, endedB{false};
    Status                 resultA = Status::NOT_OPEN, resultB = Status::NOT_OPEN;
    std::thread            one([&] {
        resultA = first.Mount();
        endedA.store(true, std::memory_order_release);
    });
    std::thread            two([&] {
        resultB = second.Mount();
        endedB.store(true, std::memory_order_release);
    });
    const auto             deadline = std::chrono::steady_clock::now() + std::chrono::seconds(45);
    bool                   ok       = false;
    while (!endedA.load() && !endedB.load() && std::chrono::steady_clock::now() < deadline) {
        if (first.State() == MountState::MOUNTED && second.State() == MountState::MOUNTED) {
            ok = Save(a / "note", kBefore) && Save(b / "note", kAfter) &&
                 volume.RenameWorkspace("right", "edited") == Status::SUCCESS &&
                 volume.DeleteWorkspace("left") == Status::BUSY;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const auto detach = [](auto& session, const auto& ended) {
        while (!ended.load()) {
            if (session.Unmount() == Status::SUCCESS) {
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    };
    detach(first, endedA);
    one.join();
    ok = ok && resultA == Status::SUCCESS && left.Shutdown() == Status::SUCCESS &&
         volume.DeleteWorkspace("left") == Status::SUCCESS && Save(b / "still-open", kBefore);
    detach(second, endedB);
    two.join();
    Dev::Workspace             reopened;
    std::vector<unsigned char> data;
    ok = ok && resultB == Status::SUCCESS && right.Shutdown() == Status::SUCCESS &&
         volume.OpenWorkspace("edited", reopened) == Status::SUCCESS &&
         reopened.ReadFile("/note", data) == Status::SUCCESS &&
         std::string_view(reinterpret_cast<const char*>(data.data()), data.size()) == kAfter &&
         reopened.ReadFile("/still-open", data) == Status::SUCCESS &&
         std::string_view(reinterpret_cast<const char*>(data.data()), data.size()) == kBefore &&
         reopened.Shutdown() == Status::SUCCESS && volume.Shutdown() == Status::SUCCESS;
    std::fprintf(
        stderr,
        "simultaneous=%d first=%d second=%d\n",
        ok,
        static_cast<int>(resultA),
        static_cast<int>(resultB));
    return ok;
}

/**
 * @brief Verify a read-only aggregate directory and two independently writable children.
 * @param root Private temporary parent directory.
 * @return True after host and developer API results agree on both workspaces.
 */
bool Aggregate(const std::filesystem::path& root) {
    const auto           folder = root / "mount";
    const auto           left   = folder / "left";
    const auto           right  = folder / "right";
    Dev::WorkspaceVolume volume;
    Dev::Workspace       live;
    if (volume.Open(root / "aggregate") != Status::SUCCESS ||
        volume.CreateWorkspace("left", live) != Status::SUCCESS ||
        volume.CreateWorkspace("right") != Status::SUCCESS) {
        return false;
    }
    Platform::MountSession session(volume, folder.string());
    std::atomic<bool>      ended{false};
    Status                 result = Status::IO_ERROR;
    std::thread            server([&] {
        result = session.Mount();
        ended.store(true);
    });

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    bool       ok       = false;
    int        step     = 0;
    std::vector<unsigned char> bytes;
    while (!ended.load() && std::chrono::steady_clock::now() < deadline) {
        if (session.State() == MountState::MOUNTED) {
            std::error_code          error;
            std::vector<std::string> names;
            for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end;
                 it.increment(error)) {
                names.push_back(it->path().filename().string());
            }
            std::sort(names.begin(), names.end());
            const auto denied = [](const char* action, int result, bool cross = false) {
                const int code = result < 0 ? errno : 0;
                std::fprintf(
                    stderr, "rejected=%s errno=%d message=%s\n", action, code, std::strerror(code));
                return cross ? code == EXDEV : code == EACCES || code == EPERM || code == EROFS;
            };
            step         = 1;
            const int fd = open((folder / "file").c_str(), O_CREAT | O_EXCL | O_RDWR, 0600);
            if (fd >= 0) {
                close(fd);
            }
            const bool failFile   = denied("open-create", fd);
            const bool failDir    = denied("mkdir", mkdir((folder / "new").c_str(), 0700));
            const bool failRemove = denied("rmdir", rmdir(right.c_str()));
            const bool failRename =
                denied("rename", rename(left.c_str(), (folder / "change").c_str()));
            ok = !error && names == std::vector<std::string>{"left", "right"} &&
                 volume.Shutdown() == Status::BUSY && failFile && failDir && failRemove &&
                 failRename;
            if (ok) {
                step = 2;
                ok   = Save(left / "note", kBefore) && Save(right / "note", kAfter);
            }
            if (ok) {
                step = 3;
                ok   = denied(
                           "move-between",
                           rename((left / "note").c_str(), (right / "cross").c_str()),
                           true) &&
                       volume.TriggerGc() == Status::SUCCESS &&
                       volume.WaitForGc() == Status::SUCCESS &&
                       live.ReadFile("/note", bytes) == Status::SUCCESS &&
                       std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()) ==
                           kBefore &&
                       HostIO(left, true);
            }
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const int error = ok ? 0 : errno;
    while (!ended.load() && session.Unmount() != Status::SUCCESS) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    server.join();
    Dev::Workspace reopened;
    ok = ok && result == Status::SUCCESS && live.ReadFile("/note", bytes) == Status::SUCCESS &&
         std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()) == kAfter &&
         live.Shutdown() == Status::SUCCESS &&
         volume.OpenWorkspace("right", reopened) == Status::SUCCESS &&
         reopened.ReadFile("/note", bytes) == Status::SUCCESS &&
         std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()) == kAfter &&
         reopened.Shutdown() == Status::SUCCESS && volume.Shutdown() == Status::SUCCESS;
    std::fprintf(
        stderr,
        "aggregate=%d step=%d mount=%d errno=%d\n",
        ok,
        step,
        static_cast<int>(result),
        error);
    return ok;
}
#endif

}

/**
 * @brief Use only an isolated test mount and remove its files after successful detach.
 * @return Zero if attach, cancellation, remount and recovery succeed.
 */
int main() {
    umask(0077);
    char pattern[] = "/private/tmp/strata-session-XXXXXXXX";
    if (!mkdtemp(pattern)) {
        return 1;
    }

    bool ok = Exercise(pattern);
#if !defined(STRATA_NO_METADATA) && !defined(STRATA_NO_HISTORY)
    ok = ok && Simultaneous(pattern) && Aggregate(pattern);
#endif
    std::error_code             ec;
    const std::filesystem::path root(pattern);
    /*
     * Remove the empty mountpoint first. Never traverse a host mount on failure.
     */
    std::filesystem::remove(root / "second", ec);
    if (!ec && std::filesystem::remove(root / "mount", ec) && !ec) {
        std::filesystem::remove_all(root, ec);
    }
    return ok && !ec ? 0 : 1;
}
