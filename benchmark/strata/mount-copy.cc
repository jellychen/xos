/**
 * @file mount-copy.cc
 * @brief Compare identical small file writes through the engine, local IPC and a real mount.
 */

#include <components/strata/fs/dev-cxx.h>
#include <components/strata/fs/profile.h>
#include <components/strata/platform/macos/native/client.h>
#include <components/strata/platform/macos/native/service.h>
#include <components/strata/platform/mount.h>
#include <components/strata/platform/macos/nfs.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <thread>

#include <copyfile.h>
#include <fcntl.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

using namespace XOS::Strata;
using namespace Platform::Native;
using Dev::Status;
using Clock = std::chrono::steady_clock;
using Path  = std::filesystem::path;

/**
 * @brief Measures front-end latency separately from final synchronization.
 */
struct Trial {
    /**
     * @brief Identical unique bytes for each backend.
     */
    std::vector<std::string> data_;
    /**
     * @brief Per-file latencies in microseconds and timed group duration in seconds.
     */
    std::vector<double> samples_;
    double              seconds_ = 0, flush_ = 0;
    /**
     * @brief Synchronizations on the serving thread.
     */
    Detail::Profile      profile_;
    Platform::NfsMetrics rpc_;

    /**
     * @brief Optional staged source directory and separate namespace phase timings.
     */
    Path   source_;
    double read_ = 0, rename_ = 0, remove_ = 0;
    bool   all_ = false;

    /**
     * @brief Refuse a fallback result when benchmarking the native extension.
     */
    bool native_only_ = false;
};

/**
 * @brief Create, write and close each file, counting close in the latency sample.
 * @param trial Input bytes and output timings.
 * @param writeOne Backend-specific operation.
 * @return False on the first failed operation.
 */
template <class Write>
bool Measure(Trial& trial, const Write& writeOne) {
    trial.samples_.clear();
    trial.samples_.reserve(trial.data_.size());
    const auto start = Clock::now();
    for (std::size_t i = 0; i < trial.data_.size(); ++i) {
        const auto before = Clock::now();
        if (!writeOne(std::to_string(i), trial.data_[i])) {
            return false;
        }
        trial.samples_.push_back(
            std::chrono::duration<double, std::micro>(Clock::now() - before).count());
    }
    trial.seconds_ = std::chrono::duration<double>(Clock::now() - start).count();
    return true;
}

/**
 * @brief Print only completed and verified trials.
 * @param trial Measurements for this path.
 * @param name Actual backend or explicitly identified component test.
 */
void Print(Trial& trial, const char* name) {
    auto& times = trial.samples_;
    std::sort(times.begin(), times.end());
    std::printf(
        "%s,%zu,%zu,%.3f,%.3f,%.2f,%.2f,%.2f,%llu,%.3f,%.3f,%.3f,%.3f,pass\n",
        name,
        times.size(),
        trial.data_[0].size(),
        trial.seconds_ * 1000,
        trial.flush_ * 1000,
        times.size() / trial.seconds_,
        times[times.size() / 2],
        times[(times.size() * 99 - 1) / 100],
        static_cast<unsigned long long>(trial.profile_.syncs_),
        trial.profile_.sync_ / 1e6,
        trial.read_ * 1000,
        trial.rename_ * 1000,
        trial.remove_ * 1000);
    for (std::size_t i = 0; i < trial.rpc_.calls_.size(); ++i) {
        if (trial.rpc_.calls_[i]) {
            std::fprintf(
                stderr,
                "%zu,%zu,%zu,%llu,%llu,%llu,%.3f\n",
                times.size(),
                trial.data_[0].size(),
                i,
                trial.rpc_.calls_[i],
                trial.rpc_.failures_[i],
                trial.rpc_.syncs_[i],
                trial.rpc_.sync_ns_[i] / 1e6);
        }
    }
    if (trial.rpc_.calls_[7]) {
        std::fprintf(
            stderr,
            "writes,%llu,%llu,%llu\n",
            trial.rpc_.writes_[0],
            trial.rpc_.writes_[1],
            trial.rpc_.writes_[2]);
    }
    std::fflush(stdout);
}

/**
 * @brief Exercise the same host system calls on local storage and the mounted folder.
 * @param trial Identical workload.
 * @param folder Writable host directory.
 * @return True after closing every file.
 */
bool Host(Trial& trial, const Path& folder) {
    if (!trial.source_.empty()) {
        const auto flags = (trial.all_ ? COPYFILE_ALL : COPYFILE_DATA) | COPYFILE_EXCL;
        if (!Measure(trial, [&](const std::string& leaf, const std::string&) {
                return copyfile(
                           (trial.source_ / leaf).c_str(),
                           (folder / leaf).c_str(),
                           nullptr,
                           flags) == 0;
            })) {
            std::fprintf(
                stderr, "copyfile stopped at %zu, errno=%d\n", trial.samples_.size(), errno);
            return false;
        }

        /*
         * Time the first host read before touching any volume through the SDK.
         * Verify all bytes here, then verify the retained half again after reopen.
         */
        std::string bytes(trial.data_[0].size(), '\0');
        auto        start = Clock::now();
        for (std::size_t i = 0; i < trial.data_.size(); ++i) {
            const int fd = open((folder / std::to_string(i)).c_str(), O_RDONLY);
            if (fd < 0) {
                return false;
            }
            std::size_t pos = 0;
            while (pos < bytes.size()) {
                const auto count = read(fd, bytes.data() + pos, bytes.size() - pos);
                if (count <= 0) {
                    close(fd);
                    return false;
                }
                pos += count;
            }
            if (close(fd) || bytes != trial.data_[i]) {
                return false;
            }
        }
        trial.read_ = std::chrono::duration<double>(Clock::now() - start).count();
        start       = Clock::now();
        for (std::size_t i = 0; i < trial.data_.size(); ++i) {
            const auto leaf = std::to_string(i);
            if (rename((folder / leaf).c_str(), (folder / ("new-" + leaf)).c_str())) {
                return false;
            }
        }
        trial.rename_ = std::chrono::duration<double>(Clock::now() - start).count();
        start         = Clock::now();
        for (std::size_t i = 1; i < trial.data_.size(); i += 2) {
            if (unlink((folder / ("new-" + std::to_string(i))).c_str())) {
                return false;
            }
        }
        trial.remove_ = std::chrono::duration<double>(Clock::now() - start).count();
        return true;
    }
    return Measure(trial, [&](const std::string& name, const std::string& data) {
        const int fd = open((folder / name).c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600);
        if (fd < 0) {
            return false;
        }
        const auto count = write(fd, data.data(), data.size());
        return close(fd) == 0 && count == static_cast<ssize_t>(data.size());
    });
}

/**
 * @brief Run the same callback protocol without pretending to test the kernel.
 * @param trial Input data and profile.
 * @param tree Bound aggregate volume.
 * @return True after the server has drained all requests.
 */
bool Local(Trial& trial, Platform::MountTree& tree) {
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair) < 0) {
        return false;
    }
    int         result = 0;
    std::thread server([&] {
        Detail::current_profile = &trial.profile_;
        Service service(tree);
        result = Configure(pair[0]);
        while (!result) {
            result = service.Step(pair[0]);
        }
        if (result == ECONNRESET) {
            result = service.Finish();
        }
        close(pair[0]);
    });
    bool        ok = false;
    {
        Client  client;
        Message root;
        Message work{.op_ = Operation::LOOKUP};
        ok = client.Attach(pair[1]) == 0 && !client.Call(root) && !client.Call(work, "work") &&
             Measure(trial, [&](const std::string& name, const std::string& data) {
                 Message file{.op_ = Operation::CREATE, .item_ = work.item_, .mode_ = 0600};
                 if (client.Call(file, name)) {
                     return false;
                 }
                 Message write{.op_ = Operation::WRITE, .item_ = file.item_};
                 Message close{.op_ = Operation::CLOSE, .item_ = file.item_};
                 Message release{.op_ = Operation::RECLAIM, .item_ = file.item_};
                 return !client.Call(write, data) &&
                        write.size_ == static_cast<std::int64_t>(data.size()) &&
                        !client.Call(close) && !client.Call(release);
             });
        Message    sync{.op_ = Operation::SYNC};
        const auto before = Clock::now();
        ok                = ok && !client.Call(sync);
        trial.flush_      = std::chrono::duration<double>(Clock::now() - before).count();
    }
    server.join();
    return ok && !result;
}

/**
 * @brief Mount a fresh aggregate and detach only that session.
 * @param trial Timed write workload.
 * @param directory Existing isolated catalog.
 * @param target Private empty folder.
 * @param name Receives the actual driver observed while mounted.
 * @return True on successful native I/O and clean detach.
 */
bool Mount(Trial& trial, Dev::WorkspaceVolume& directory, const Path& target, const char*& name) {
    Platform::MountSession session(
        directory, target.string(), Platform::MountSession::Visibility::PRIVATE_FOLDER);
    std::atomic<bool> done{false};
    Status            result = Status::IO_ERROR;
    std::thread       server([&] {
        Detail::current_profile        = &trial.profile_;
        Platform::NfsMetrics::current_ = &trial.rpc_;
        result                         = session.Mount(
            trial.native_only_ ? Platform::MountPolicy::FSKIT_ONLY
                               : Platform::MountPolicy::AUTOMATIC);
        if (result != Status::SUCCESS) {
            std::fprintf(
                stderr,
                "mount failed status=%d errno=%d required=%s\n",
                static_cast<int>(result),
                errno,
                trial.native_only_ ? "FSKit" : "automatic");
        }
        done.store(true);
    });

    const auto deadline = Clock::now() + std::chrono::seconds(45);
    while (!done.load() && Clock::now() < deadline &&
           session.State() != Platform::MountState::MOUNTED) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    const auto backend = session.Backend();
    name               = backend == Platform::MountBackend::FSKIT ? "FSKit" : "NFSv3";
    bool ok            = (backend == Platform::MountBackend::FSKIT ||
                          (!trial.native_only_ && backend == Platform::MountBackend::NFS_V3)) &&
                         Host(trial, target / "work");
    /*
     * Teardown and server polling are outside the copy timer. A later reopen
     * checks content independently of the kernel's page cache.
     */
    trial.flush_ = -0.001;
    while (!done.load() && session.Unmount() != Status::SUCCESS) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    server.join();
    return ok && result == Status::SUCCESS;
}

/**
 * @brief Use a different volume for every test and verify every byte after reopen.
 * @param trial Data and profile.
 * @param root Private staging parent.
 * @param index Independent workload index.
 * @param kind Local directory, direct engine, IPC or real mount.
 * @return True after verification.
 */
bool Run(Trial& trial, const Path& root, int index, int kind) {
    const auto file   = root / std::to_string(index);
    const auto target = root / "mount";
    trial.profile_    = {};
    trial.rpc_        = {};
    trial.flush_      = -0.001;
    if (!kind) {
        struct statfs storage{};
        if (mkdir(file.c_str(), 0700) || statfs(file.c_str(), &storage) || !Host(trial, file)) {
            return false;
        }
        std::string bytes(trial.data_[0].size(), '\0');
        for (std::size_t i = 0; i < trial.data_.size(); ++i) {
            const auto leaf = (trial.source_.empty() ? "" : "new-") + std::to_string(i);
            const int  fd   = open((file / leaf).c_str(), O_RDONLY);
            if (!trial.source_.empty() && i % 2) {
                if (fd >= 0 || errno != ENOENT) {
                    return false;
                }
                continue;
            }
            if (fd < 0) {
                return false;
            }
            const auto n = read(fd, bytes.data(), bytes.size());
            if (close(fd) || n != static_cast<ssize_t>(bytes.size()) || bytes != trial.data_[i]) {
                return false;
            }
        }
        Print(trial, storage.f_fstypename);
        return true;
    }

    Dev::WorkspaceVolume directory;
    if (directory.Open(file) != Status::SUCCESS ||
        directory.CreateWorkspace("work") != Status::SUCCESS) {
        return false;
    }
    const char* name = kind == 1 ? "direct" : kind == 4 ? "direct-WAL" : "IPC-only";
    bool        ok   = false;
    if (kind == 3) {
        ok = Mount(trial, directory, target, name);
    } else {
        Platform::MountTree tree(nullptr);
        if (tree.Bind(directory)) {
            return false;
        }
        if (kind == 2) {
            ok = Local(trial, tree);
        } else {
            if (kind == 4) {
                tree.EnableGroupedWal();
            }
            Detail::current_profile = &trial.profile_;
            ok = Measure(trial, [&](const std::string& leaf, const std::string& data) {
                const int fd = tree.Open("/work/" + leaf, O_CREAT | O_EXCL | O_WRONLY, 0600);
                if (fd < 0) {
                    return false;
                }
                const auto count = tree.Pwrite(fd, data.data(), data.size(), 0);
                return !tree.Close(fd) && count == static_cast<std::int64_t>(data.size());
            });
            const auto before       = Clock::now();
            ok                      = ok && tree.Flush() == 0;
            trial.flush_            = std::chrono::duration<double>(Clock::now() - before).count();
            Detail::current_profile = nullptr;
        }
    }

    Dev::Workspace reader;
    if (!ok || directory.Shutdown() != Status::SUCCESS || directory.Open(file) != Status::SUCCESS ||
        reader.Open(directory, "work") != Status::SUCCESS) {
        return false;
    }
    std::vector<unsigned char> bytes;
    for (std::size_t i = 0; i < trial.data_.size(); ++i) {
        const auto& expected = trial.data_[i];
        const auto  leaf     = "/" + std::to_string(i);
        if (!trial.source_.empty() && reader.ReadFile(leaf, bytes) != Status::NOT_FOUND) {
            return false;
        }
        const auto status =
            reader.ReadFile(trial.source_.empty() ? leaf : "/new-" + std::to_string(i), bytes);
        if (!trial.source_.empty() && i % 2) {
            if (status != Status::NOT_FOUND) {
                return false;
            }
            continue;
        }
        if (status != Status::SUCCESS || bytes.size() != expected.size() ||
            std::memcmp(bytes.data(), expected.data(), bytes.size())) {
            return false;
        }
    }
    if (reader.VerifyStorage() != Status::SUCCESS || reader.Shutdown() != Status::SUCCESS ||
        directory.Shutdown() != Status::SUCCESS) {
        return false;
    }
    Print(trial, name);
    return true;
}

}

/**
 * @brief Rotate driver order and remove the staging directory only after detach.
 * @param argc Program and optional folder workload.
 * @param argv Select --fskit, --folder, --all or --quick to copy staged files.
 * @return Zero if all content and storage checks passed.
 */
int main(int argc, char** argv) {
    const std::string_view option = argc > 1 ? argv[1] : "";
    /*
     * Launch Services may start the packaged probe for registration only.
     * A real benchmark must always be an explicit FSKit-only invocation.
     */
    if (std::string_view(argv[0]).ends_with("/StrataProbe") && option != "--fskit") {
        return argc == 1 ? 0 : 2;
    }
    if (argc > 2 || (!option.empty() && option != "--folder" && option != "--fskit" &&
                     option != "--all" && option != "--quick")) {
        return 2;
    }
    umask(0077);
    char folder[] = "/private/tmp/strata-copy-XXXXXXXX";
    if (!mkdtemp(folder)) {
        return 1;
    }
    const Path root(folder);
    const auto mount = root / "mount";
    if (mkdir(mount.c_str(), 0700)) {
        return 1;
    }
    std::puts(
        "path,files,bytes_each,copy_ms,flush_ms,files_per_s,p50_us,p99_us,server_syncs,server_sync_"
        "ms,read_ms,rename_ms,remove_half_ms,verified");
    Trial trial;
    bool  ok                          = true;
    int   index                       = 0;
    trial.all_                        = option == "--all";
    trial.native_only_                = option == "--fskit";
    const bool             folderTest = !option.empty();
    const bool             quick      = option == "--quick";
    const std::vector<int> sizes      = !folderTest ? std::vector<int>{4096, 1048576}
                                        : quick ? std::vector<int>{4096}
                                                : std::vector<int>{4096, 65536, 1048576, 16777216};
    for (const int size : sizes) {
        std::mt19937 generator(6318);
        const int    count = !folderTest       ? (size == 4096 ? 128 : 8)
                             : quick           ? 16
                             : size == 4096    ? 1000
                             : size == 65536   ? 64
                             : size == 1048576 ? 16
                                               : 2;
        trial.data_.assign(count, std::string(size, '\0'));
        for (auto& data : trial.data_) {
            for (char& byte : data) {
                byte = static_cast<char>(generator());
            }
        }
        if (folderTest) {
            const auto source = root / ("source-" + std::to_string(size));
            trial.source_.clear();
            ok            = ok && mkdir(source.c_str(), 0700) == 0 && Host(trial, source);
            trial.source_ = source;
        }
        for (int round = 0; ok && round < (quick ? 1 : 3); ++round) {
            for (int n = 0; ok && n < (folderTest ? 2 : 5); ++n) {
                const int kind = trial.native_only_ ? (1 - n) * 3
                                 : folderTest       ? ((n + round) % 2) * 3
                                                    : (n + round) % 5;
                ok             = Run(trial, root, index++, kind);
            }
        }
    }
    if (!ok) {
        std::fprintf(stderr, "failed trial=%d\n", index);
    }
    std::error_code error;
    if (std::filesystem::remove(mount, error) && !error) {
        std::filesystem::remove_all(root, error);
    }
    return ok && !error ? 0 : 1;
}
