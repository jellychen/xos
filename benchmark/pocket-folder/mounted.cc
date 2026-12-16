/**
 * @file mounted.cc
 * @brief Checks kernel reads, writes and root isolation through real application mounts.
 */

#include "mounted.h"
#include <app/pocket-folder/biz/storage/disk.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <thread>

#ifdef __APPLE__
#include <app/pocket-folder/platform/desktop.h>
#include <app/pocket-folder/platform/finder-import.h>
#include <copyfile.h>
#include <cstdlib>
#include <random>
#include <sys/mount.h>
#endif

namespace XOS::PocketFolder {

namespace {
using namespace std::chrono_literals;

/**
 * @brief Poll the real service through startup or until all handles have drained.
 * @param disk Isolated test disk.
 * @param ready True to wait for registration, false to wait for cleanup.
 * @return Whether the expected state was reached.
 */
bool Wait(Disk& disk, bool ready) {
    const auto limit = std::chrono::steady_clock::now() + 20s;
    while (std::chrono::steady_clock::now() < limit) {
        Status result = Status::SUCCESS;
        (void)disk.Poll(result);
        if (result != Status::SUCCESS) {
            std::fprintf(
                stderr, "Mount worker returned status %u\n", static_cast<unsigned>(result));
            return false;
        }
        auto* mount = disk.Connection();
        if (!mount) {
            return !ready;
        }
        if (ready && mount->State() == Strata::Platform::MountState::MOUNTED) {
            return true;
        }
        std::this_thread::sleep_for(15ms);
    }
    return false;
}

/**
 * @brief Exercise the host filesystem using ordinary streams and namespace operations.
 * @param path Directory exposed by the kernel.
 * @param value New content.
 * @return True after a successful replacement and deletion.
 */
bool Exchange(const std::filesystem::path& path, const std::string& value) {
    const auto old  = path / "note.txt";
    const auto temp = path / "new.txt";
    {
        std::ifstream input(old);
        std::string   previous;
        if (!std::getline(input, previous) || previous.empty()) {
            std::perror("read note");
            return false;
        }
    }
    std::ofstream output(temp, std::ios::binary);
    output << value;
    output.close();
    std::error_code error;
    if (!output || !std::filesystem::remove(old, error)) {
        std::perror("write/remove");
        return false;
    }
    std::filesystem::rename(temp, old, error);
    if (error) {
        std::fprintf(stderr, "rename failed %d\n", error.value());
        return false;
    }
    std::ifstream copy(old, std::ios::binary);
    std::string   bytes{std::istreambuf_iterator<char>(copy), {}};
    return bytes == value;
}

/**
 * @brief Copy a complete tree with host metadata as a desktop file manager would.
 * @param from Existing source folder.
 * @param to New destination folder.
 * @return True on success, including nested files and empty directories.
 */
bool CopyFolder(const std::filesystem::path& from, const std::filesystem::path& to) {
#ifdef __APPLE__
    if (copyfile(
            from.c_str(), to.c_str(), nullptr, COPYFILE_ALL | COPYFILE_RECURSIVE | COPYFILE_EXCL) !=
        0) {
        std::fprintf(stderr, "copyfile %s -> %s, error %d\n", from.c_str(), to.c_str(), errno);
        return false;
    }
#else
    std::error_code error;
    std::filesystem::copy(from, to, std::filesystem::copy_options::recursive, error);
    if (error) {
        return false;
    }
#endif
    return true;
}

/**
 * @brief Make repeated changes after a workspace is already dirty and verify cache invalidation.
 * @param disk Test volume with two mounted workspaces.
 * @param root Host-facing root.
 * @return True if reads stay quiet and writes are published to the matching listing.
 */
bool LiveEdits(Disk& disk, const std::filesystem::path& root) {
    auto&      data   = disk.directory_;
    auto&      volume = disk.Catalog();
    auto&      mount  = *disk.Connection();
    const auto poll   = [&] {
        for (int i = 0; i < 5000 && data.Loading(); ++i) {
            if (data.Poll()) {
                break;
            }
            std::this_thread::sleep_for(1ms);
        }
        return !data.Loading() && data.Result() == Status::SUCCESS;
    };
    const auto check = [&] { return data.CheckChanges(volume, mount, "Data", "/"); };
    const auto other = mount.ChangeStamp(volume, "Protected");
    data.Start(volume, &mount, "Data", "/", 0);
    if (!poll() || check()) {
        return false;
    }
    const auto      item = root / "Data" / "测试文件夹";
    std::error_code error;
    if (!std::filesystem::create_directory(item, error) || !check() || check() || !poll() ||
        !data.TakeRefresh() || data.TakeRefresh() ||
        std::find(data.Names().begin(), data.Names().end(), "测试文件夹") == data.Names().end()) {
        return false;
    }
    for (auto value : {"first", "other"}) {
        std::ofstream write(item / "内容.txt", std::ios::binary);
        write << value;
        write.close();
        if (!write || !check() || !poll() || !data.TakeRefresh()) {
            return false;
        }
        std::ifstream input(item / "内容.txt", std::ios::binary);
        if (std::string(std::istreambuf_iterator<char>(input), {}) != value || check()) {
            return false;
        }
    }
    if (std::filesystem::remove_all(item, error) < 2 || error || !check() || !poll() ||
        std::find(data.Names().begin(), data.Names().end(), "测试文件夹") != data.Names().end() ||
        other != mount.ChangeStamp(volume, "Protected") || data.Close() != Status::SUCCESS) {
        return false;
    }
    std::puts(
        "PASS mounted cache invalidation, same-size overwrite, idle reads, isolated workspace");
    return true;
}

/**
 * @brief Exercise host folder operations against a real mounted workspace.
 * @param disk Disk sharing the mount with the native app.
 * @param root Current whole-disk mount.
 * @param value Binary payload to preserve across operations and reopen.
 * @param saved Receives the snapshot taken before the original folder was removed.
 * @return True if host reads, snapshot creation and root protection all succeed.
 */
bool FolderRoundTrip(
    Disk&                        disk,
    const std::filesystem::path& root,
    const std::string&           value,
    std::int64_t&                saved) {
    namespace fs = std::filesystem;
    std::error_code error;
    if (fs::create_directory(root / "blocked", error) || !error ||
        fs::remove(root / "Protected", error) || !error) {
        return false;
    }
    fs::rename(root / "Protected", root / "changed", error);
    if (!error || !fs::is_directory(root / "Protected", error)) {
        return false;
    }
    const auto data      = root / "Data";
    const auto source    = data / "新建文件夹";
    const auto duplicate = data / "副本";
    const auto renamed   = data / "已整理";
    const auto relative  = fs::path("图集") / "作品.bin";
    const auto external  = root.parent_path() / "导出";
    if (!fs::create_directories(source / "图集", error) ||
        !fs::create_directory(source / "空目录", error)) {
        std::fprintf(stderr, "mkdir: %s\n", error.message().c_str());
        return false;
    }
    std::ofstream stream(source / relative, std::ios::binary);
    stream.write(value.data(), value.size());
    stream.close();
    if (!stream || !CopyFolder(source, duplicate)) {
        return false;
    }
    fs::rename(duplicate, renamed, error);
    if (error || !fs::is_directory(renamed / "空目录", error) || !CopyFolder(renamed, external)) {
        std::fprintf(stderr, "folder rename or copy out: %s\n", error.message().c_str());
        return false;
    }
    std::ifstream read(external / relative, std::ios::binary);
    std::string   bytes{std::istreambuf_iterator<char>(read), {}};
    const auto    imported = data / "导入";
    const auto    exported = root.parent_path() / "再次导出";
    if (bytes != value || !CopyFolder(external, imported) || !CopyFolder(imported, exported)) {
        return false;
    }
    std::ifstream again(exported / relative, std::ios::binary);
    if (std::string(std::istreambuf_iterator<char>(again), {}) != value ||
        !fs::is_directory(exported / "空目录", error)) {
        return false;
    }
    // Only real companion metadata may be omitted. User files sharing the
    // prefix must stay visible even when a corresponding ordinary file exists.
    const auto mixed = data / "点文件";
    if (!fs::create_directory(mixed, error)) {
        return false;
    }
    for (const auto* name : {"原稿", "._原稿", "._独立"}) {
        std::ofstream out(mixed / name, std::ios::binary);
        out.write(value.data(), 128);
        out.close();
        if (!out) {
            return false;
        }
    }
    bool paired = false, standalone = false;
    for (const auto& entry : fs::directory_iterator(mixed, error)) {
        paired |= entry.path().filename() == "._原稿";
        standalone |= entry.path().filename() == "._独立";
    }
    if (error || !paired || !standalone || fs::remove_all(mixed, error) < 4 || error) {
        return false;
    }
    std::puts("PASS repeated recursive copy, empty folders, ordinary ._ names, protected root");
    if (disk.Use("Data", [&](Workspace& space) {
            return space.CreateVersion(saved, "Before removal");
        }) != Status::SUCCESS) {
        return false;
    }
    if (fs::remove_all(source, error) < 4 || error || fs::exists(source, error) || error ||
        fs::remove_all(data / "导入", error) < 4 || error) {
        std::fprintf(stderr, "recursive removal: %s\n", error.message().c_str());
        return false;
    }
    return true;
}

#ifdef __APPLE__
/**
 * @brief Compare recursive host copies into a workspace and the Desktop import queue.
 * @param folder Empty, exclusive test directory.
 * @return True after detach, reopen and comparison of all three destination trees.
 */
bool FinderCopy(const std::filesystem::path& folder) {
    namespace fs        = std::filesystem;
    using Clock         = std::chrono::steady_clock;
    const auto source   = folder / "source";
    const auto root     = folder / "desktop";
    const auto backing  = folder / "copy.strata";
    const auto relative = [](int i) {
        return "group-" + std::to_string(i % 8) + "/" + std::to_string(i) + ".bin";
    };
    const auto payload = [](int i) {
        std::string  bytes(4096, '\0');
        std::mt19937 generator(731 + i);
        for (auto& byte : bytes) {
            byte = static_cast<char>(generator());
        }
        return bytes;
    };
    constexpr int kFiles = 256;
    for (int i = 0; i < kFiles; ++i) {
        const auto path = source / relative(i);
        fs::create_directories(path.parent_path());
        std::ofstream stream(path, std::ios::binary);
        stream << payload(i);
        stream.close();
        if (!stream) {
            return false;
        }
    }

    Disk disk;
    if (!fs::create_directory(root) || disk.Open(backing, true) != Status::SUCCESS ||
        disk.Catalog().CreateWorkspace("Work") != Status::SUCCESS ||
        disk.Attach(root.string(), Platform::DiskIdentity(root)) != Status::SUCCESS ||
        !Wait(disk, true)) {
        return false;
    }
    struct statfs host{};
    const auto    work = root / "Work";
    if (statfs(work.c_str(), &host)) {
        return false;
    }
    const auto elapsed = [](Clock::time_point start) {
        return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    };
    const auto mounted = Clock::now();
    if (!CopyFolder(source, work / "project")) {
        return false;
    }
    std::printf(
        "copyfile recursive %s %d x 4096 B %.2f ms\n", host.f_fstypename, kFiles, elapsed(mounted));

    // Drop the same tree into the open workspace using the application's real worker.
    auto&      directory = disk.directory_;
    const auto drain     = [&] {
        const auto limit = Clock::now() + 60s;
        while (directory.Loading() && Clock::now() < limit) {
            if (directory.Poll()) {
                break;
            }
            std::this_thread::sleep_for(1ms);
        }
        return !directory.Loading() && directory.Result() == Status::SUCCESS;
    };
    directory.Start(disk.Catalog(), disk.Connection(), "Work", "/", 0);
    if (!drain()) {
        return false;
    }
    const auto driver = disk.Connection()->DriverTarget();
    const auto drop   = Clock::now();
    if (directory.Transfer(
            "/",
            0,
            [&](Workspace& space) {
                return Platform::ImportFinderItems(space, "/", {source}, backing, driver);
            }) != Status::SUCCESS ||
        !drain() || directory.TransferResult() != Status::SUCCESS) {
        return false;
    }
    std::printf("Finder drop %d x 4096 B including refresh %.2f ms\n", kFiles, elapsed(drop));
    if (directory.Close() != Status::SUCCESS ||
        !fs::is_regular_file(work / "source" / relative(0))) {
        return false;
    }

    const auto start = Clock::now();
    if (!CopyFolder(source, root / "Import")) {
        return false;
    }
    const double local  = elapsed(start);
    auto         worker = Clock::time_point{};
    Status       status = Status::SUCCESS;
    while (!disk.Poll(status)) {
        if (worker == Clock::time_point{} && disk.Connection()->Importing()) {
            worker = Clock::now();
        }
        if (Clock::now() - start > 120s) {
            return false;
        }
        std::this_thread::sleep_for(2ms);
    }
    if (status != Status::SUCCESS || worker == Clock::time_point{} ||
        !fs::is_symlink(root / "Import")) {
        return false;
    }
    std::printf(
        "Desktop %d x 4096 B local %.2f ms, worker %.2f ms, total %.2f ms\n",
        kFiles,
        local,
        elapsed(worker),
        elapsed(start));
    const auto original = disk.Connection()->TakeOriginal();
    if (original.empty() || disk.Connection()->RequestStop(false) != Status::SUCCESS ||
        !Wait(disk, false) || disk.Close() != Status::SUCCESS ||
        disk.Open(backing, false) != Status::SUCCESS) {
        return false;
    }

    for (const auto& name : {std::string("Work"), std::string("Import")}) {
        if (disk.Use(name, [&](Workspace& space) {
                std::vector<unsigned char> data;
                const std::string          base = name == "Work" ? "/project/" : "/";
                for (int i = 0; i < kFiles; ++i) {
                    const auto expected = payload(i);
                    if (space.ReadFile(base + relative(i), data) != Status::SUCCESS ||
                        std::string(data.begin(), data.end()) != expected) {
                        return Status::IO_ERROR;
                    }
                    if (name == "Work" &&
                        (space.ReadFile("/source/" + relative(i), data) != Status::SUCCESS ||
                         std::string(data.begin(), data.end()) != expected)) {
                        return Status::IO_ERROR;
                    }
                    if (name == "Import") {
                        std::ifstream saved(folder / original / relative(i), std::ios::binary);
                        if (!saved ||
                            std::string(std::istreambuf_iterator<char>(saved), {}) != expected) {
                            return Status::IO_ERROR;
                        }
                    }
                }
                return space.VerifyStorage();
            }) != Status::SUCCESS) {
            return false;
        }
    }
    std::puts("PASS recursive copies and desktop originals after reopen");
    return disk.Close() == Status::SUCCESS;
}

/**
 * @brief Exercise the public Finder directory and reopen the backing volume without the driver.
 * @param folder Isolated directory serving as a simulated Desktop.
 * @return True when every admitted folder and original still has its expected contents.
 */
bool FinderCreation(const std::filesystem::path& folder) {
    namespace fs = std::filesystem;
    Disk                     disk;
    const auto               file     = folder / "finder.strata";
    const auto               root     = folder / "桌面盘";
    const auto               project  = root / "新项目";
    const auto               original = folder / "新项目 (Original)";
    std::vector<std::string> names;
    if (!fs::create_directory(root) || disk.Open(file, true) != Status::SUCCESS ||
        disk.Catalog().CreateWorkspace("Protected") != Status::SUCCESS ||
        disk.Attach(root.string(), Platform::DiskIdentity(root)) != Status::SUCCESS ||
        !Wait(disk, true)) {
        return false;
    }
    const auto collect = [&](Status expected) {
        const auto limit = std::chrono::steady_clock::now() + 10s;
        while (std::chrono::steady_clock::now() < limit) {
            Status     result  = Status::SUCCESS;
            const bool changed = disk.Poll(result);
            if (disk.Connection()->Importing() &&
                disk.Connection()->RequestStop(false) != Status::BUSY) {
                return false;
            }
            if (disk.List(names) != Status::SUCCESS ||
                std::any_of(names.begin(), names.end(), [](const auto& name) {
                    return name.starts_with(".pocket-import-");
                })) {
                return false;
            }
            if (changed) {
                if (result != expected) {
                    std::fprintf(
                        stderr, "Desktop import status %u\n", static_cast<unsigned>(result));
                }
                return result == expected;
            }
            std::this_thread::sleep_for(25ms);
        }
        return false;
    };

    std::error_code error;
    if (fs::remove(root / "Protected", error) || !error ||
        !fs::create_directory(root / "未命名文件夹")) {
        return false;
    }
    fs::rename(root / "未命名文件夹", root / "空工作区");
    if (!collect(Status::SUCCESS) || !fs::is_symlink(root / "空工作区") ||
        fs::exists(folder / "空工作区 (Original)") || names.size() != 2) {
        return false;
    }
    std::puts("PASS Finder mkdir, immediate rename, protected links and empty workspace");
    const std::string bytes(2 * 1024 * 1024 + 29, '\x5a');
    fs::create_directories(project / "子目录/空目录");
    std::ofstream(project / "子目录/data.bin", std::ios::binary) << bytes;
    std::ofstream(original) << "keep";
    const auto contents = [](const fs::path& path) {
        std::ifstream stream(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(stream), {});
    };
    if (!collect(Status::SUCCESS) || !fs::is_symlink(project) || names.size() != 3 ||
        disk.Connection()->TakeOriginal() != "新项目 (Original 2)" ||
        contents(original) != "keep" || !fs::is_directory(project / "子目录/空目录") ||
        contents(project / "子目录/data.bin") != bytes ||
        contents(folder / "新项目 (Original 2)/子目录/data.bin") != bytes) {
        return false;
    }
    std::ofstream(project / "after.txt") << "after";

    // Simulate quitting immediately after mkdir, then adding a file before publication.
    const auto late = root / "追加资料";
    fs::create_directory(late);
    Status state = Status::SUCCESS;
    if (!disk.Working() || disk.Connection()->RequestStop(false) != Status::BUSY ||
        disk.Poll(state) || state != Status::SUCCESS || !disk.Connection()->Importing()) {
        return false;
    }
    std::this_thread::sleep_for(200ms);
    std::ofstream(late / "late.txt") << "added while pending";
    if (!collect(Status::SUCCESS) || contents(late / "late.txt") != "added while pending" ||
        !fs::is_symlink(late) || names.size() != 4 ||
        contents(folder / disk.Connection()->TakeOriginal() / "late.txt") !=
            "added while pending") {
        return false;
    }
    std::puts("PASS disconnect barrier and a late file added before publication");
    fs::create_directory(root / "外部链接");
    fs::create_symlink(original, root / "外部链接/alias");
    if (!collect(Status::INVALID_ARGUMENT) || names.size() != 4 ||
        !fs::is_symlink(root / "外部链接/alias") || contents(original) != "keep") {
        return false;
    }
    if (disk.Connection()->RequestStop(false) != Status::SUCCESS || !Wait(disk, false) ||
        !fs::is_symlink(root / "外部链接/alias") || fs::is_symlink(project) ||
        disk.Close() != Status::SUCCESS || disk.Open(file, false) != Status::SUCCESS ||
        disk.List(names) != Status::SUCCESS || names.size() != 4 ||
        disk.Use("新项目", [&](Workspace& space) {
            std::vector<unsigned char> data;
            return space.ReadFile("/子目录/data.bin", data) == Status::SUCCESS &&
                           std::string(data.begin(), data.end()) == bytes &&
                           space.ReadFile("/after.txt", data) == Status::SUCCESS &&
                           std::string(data.begin(), data.end()) == "after"
                       ? Status::SUCCESS
                       : Status::IO_ERROR;
        }) != Status::SUCCESS) {
        return false;
    }
    std::puts(
        "PASS Finder populated tree, backup collision, alias rejection and byte-exact reopen");
    return disk.Close() == Status::SUCCESS;
}
#endif
}

/**
 * @brief Run two whole-disk mount round trips on a new directory.
 * @param folder Exclusive new temporary directory.
 * @return True if the host and reopened workspace agree.
 */
bool MountedRoundTrip(const std::filesystem::path& folder) {
#ifdef __APPLE__
    if (std::getenv("POCKET_COPY_TEST")) {
        return FinderCopy(folder);
    }
    if (!FinderCreation(folder)) {
        std::fputs("Finder workspace import failed\n", stderr);
        return false;
    }
#endif
    Disk            disk;
    const auto      backing = folder / "mount.strata";
    const auto      target  = folder / "mounted";
    std::error_code error;
    if (!std::filesystem::create_directory(target, error) ||
        disk.Open(backing, true) != Status::SUCCESS ||
        disk.Catalog().CreateWorkspace("Data") != Status::SUCCESS ||
        disk.Catalog().CreateWorkspace("Protected") != Status::SUCCESS ||
        disk.Use("Data", [](Workspace& space) { return space.WriteFile("/note.txt", "start"); }) !=
            Status::SUCCESS) {
        return false;
    }
    std::int64_t saved = 0;
    std::string  payload(256 * 1024 + 17, '\0');
    for (std::size_t i = 0; i < payload.size(); ++i) {
        payload[i] = static_cast<char>((i * 19) ^ (i >> 7));
    }
    for (const std::string content : {"第一次写入", "再次连接"}) {
        if (disk.Attach(target.string()) != Status::SUCCESS || !Wait(disk, true)) {
            return false;
        }
        bool ok = disk.Close() == Status::BUSY && Exchange(target / "Data", content);
        if (!saved) {
            ok = ok && LiveEdits(disk, target);
            ok = ok && FolderRoundTrip(disk, target, payload, saved);
        }
        Status detach = Status::SUCCESS;
#ifdef __APPLE__
        std::ifstream reader;
        if (content == "再次连接") {
            reader.open(target / "Data/note.txt", std::ios::binary);
            if (!reader || reader.peek() == EOF || disk.Connection()->Stop() != Status::BUSY ||
                !disk.MountCount() || disk.Close() != Status::BUSY) {
                return false;
            }
            detach = disk.Connection()->RequestStop(true);
            if (disk.Connection()->RequestStop(true) != Status::BUSY) {
                return false;
            }
        } else
#endif
        {
            detach = disk.Connection()->RequestStop(false);
        }
        if (detach != Status::SUCCESS || !Wait(disk, false) || !ok ||
            !std::filesystem::is_empty(target, error) || disk.Close() != Status::SUCCESS ||
            disk.Open(backing, false) != Status::SUCCESS) {
            return false;
        }
        std::vector<unsigned char> data;
        if (disk.Use("Data", [&](Workspace& space) { return space.ReadFile("/note.txt", data); }) !=
                Status::SUCCESS ||
            std::string(data.begin(), data.end()) != content) {
            return false;
        }
        std::vector<unsigned char> history;
        if (disk.Use(
                "Data",
                [&](Workspace& space) {
                    Strata::Version info{};
                    if (space.Stat("/新建文件夹", info) != Status::NOT_FOUND ||
                        space.Stat("/导入", info) != Status::NOT_FOUND ||
                        space.ReadFile("/已整理/图集/作品.bin", data) != Status::SUCCESS) {
                        return Status::IO_ERROR;
                    }
                    return space.At(saved).ReadFile("/新建文件夹/图集/作品.bin", history);
                }) != Status::SUCCESS ||
            data != history || std::string(data.begin(), data.end()) != payload) {
            return false;
        }
        std::puts(
            "PASS protected workspace root, nested mkdir, recursive copy in/out and within, "
            "rename, remove and byte-exact snapshot after reopen");
        std::puts("PASS mounted read, write, delete, rename, detach, reopen and compare");
    }
#ifdef __APPLE__
    std::puts(
        "PASS busy mount preserved, duplicate eject refused, forced detach and reopened content");
#endif
    return disk.Close() == Status::SUCCESS;
}

}  // namespace XOS::PocketFolder
