/**
 * @file workspace-crash.cc
 * @brief Interrupt directory changes and workspace growth with another workspace open.
 */

#include <components/strata/fs/dev-cxx.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <thread>

#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

using namespace XOS::Strata;
using Dev::Status;
using Dev::Workspace;
using Dev::WorkspaceVolume;
using Path  = std::filesystem::path;
using Bytes = std::vector<unsigned char>;

constexpr std::array
    kJobs{"create", "rename", "delete", "replace", "compact", "shared_gc", "concurrent"};

/**
 * @brief Keep release-mode failures visible.
 * @param ok Required condition.
 * @param line Failing source line.
 */
void Check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "Multi-workspace recovery failed at %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define STRATA_CHECK(expr) Check((expr), __LINE__)
#define STRATA_OK(expr) STRATA_CHECK((expr) == Status::SUCCESS)

/**
 * @brief Generate deterministic, incompressible independent reference data.
 * @param seed Fixture variant.
 * @param length Exact length.
 * @return Expected contents.
 */
Bytes Image(unsigned seed, unsigned length) {
    Bytes        data(length);
    std::mt19937 random(seed);
    std::generate(data.begin(), data.end(), [&] { return static_cast<unsigned char>(random()); });
    return data;
}

const auto kOther = Image(635, 48819);
const auto kOld   = Image(107, 70071);
const auto kNew   = Image(233, (2U << 20) + 17);
const auto kPeer  = Image(478, (2U << 20) + 119);

/**
 * @brief Establish two individually durable histories in one closed fixture.
 * @param file New host container.
 */
void Seed(const Path& file) {
    WorkspaceVolume volume;
    Workspace       left, right;
    STRATA_OK(volume.Open(file));
    STRATA_OK(volume.CreateWorkspace("a", left));
    STRATA_OK(volume.CreateWorkspace("b", right));
    std::int64_t id = 0;
    STRATA_OK(left.WriteFile("/doc", kOther));
    STRATA_OK(left.CreateVersion(id));
    STRATA_OK(right.WriteFile("/doc", kOld));
    STRATA_OK(right.CreateVersion(id));
    STRATA_OK(left.Shutdown());
    STRATA_OK(right.Shutdown());
    STRATA_OK(volume.Shutdown());
}

/**
 * @brief Send a marker just before the operation and one after a successful return.
 * @param file Private copy of the fixture.
 * @param job Operation index.
 * @param pipe Notification descriptor.
 */
void Child(const Path& file, unsigned job, int pipe) {
    WorkspaceVolume volume;
    Workspace       left, right;
    STRATA_OK(volume.Open(file));
    STRATA_OK(volume.OpenWorkspace("a", left));
    if (job >= 3) {
        STRATA_OK(volume.OpenWorkspace("b", right));
    }
    if (job == 4) {
        STRATA_OK(right.WriteFile("/doc", kNew));
        STRATA_OK(right.Flush());
    }
    STRATA_CHECK(write(pipe, "b", 1) == 1);
    switch (job) {
    case 0: STRATA_OK(volume.CreateWorkspace("c")); break;
    case 1: STRATA_OK(volume.RenameWorkspace("b", "d")); break;
    case 2: STRATA_OK(volume.DeleteWorkspace("b")); break;
    case 3:
        STRATA_OK(right.WriteFile("/doc", kNew));
        STRATA_OK(right.Flush());
        break;
    case 4:
        STRATA_OK(volume.TriggerGc());
        STRATA_OK(volume.WaitForGc());
        STRATA_OK(right.Compact());
        break;
    case 5: {
        const int fd = right.Native().Open("/doc", O_RDWR);
        STRATA_CHECK(fd >= 0);
        STRATA_CHECK(
            right.Native().Pwrite(fd, kNew.data(), kNew.size(), 0) ==
            static_cast<std::int64_t>(kNew.size()));
        STRATA_OK(volume.TriggerMaintenance());
        STRATA_OK(volume.WaitForMaintenance());
        STRATA_OK(right.Flush());
        break;
    }
    case 6: {
        std::thread writer([&] {
            STRATA_OK(left.WriteFile("/doc", kPeer));
            STRATA_OK(left.Flush());
        });
        STRATA_OK(right.WriteFile("/doc", kNew));
        STRATA_OK(right.Flush());
        writer.join();
        break;
    }
    default: std::abort();
    }
    STRATA_CHECK(write(pipe, "a", 1) == 1);
    for (;;) {
        pause();
    }
}

/**
 * @brief Verify the independent sibling and all reachable baseline versions.
 * @param file Candidate left by a dead writer.
 * @param job Expected state transition.
 * @return Bit zero for the directory or right stream and bit one for the simultaneous peer.
 */
unsigned Recover(const Path& file, unsigned job) {
    WorkspaceVolume volume;
    STRATA_OK(volume.Open(file));
    std::vector<std::string> names;
    STRATA_OK(volume.ListWorkspaces(names));
    STRATA_CHECK(!names.empty() && names.front() == "a");
    unsigned    changed = 0;
    std::string right   = "b";
    if (job == 0 && names.size() == 3 && names.back() == "c") {
        Workspace created;
        STRATA_OK(volume.OpenWorkspace("c", created));
        std::vector<Snapshot> versions;
        STRATA_OK(created.GetVersions(versions));
        STRATA_CHECK(versions.empty() && created.Native().VerifyStorage() == 0);
        STRATA_OK(created.Shutdown());
        names.pop_back();
        changed = true;
    }
    if (job == 1 && names.back() == "d") {
        changed = true;
        right   = "d";
    }
    if (job == 2 && names.size() == 1) {
        changed = true;
    } else {
        STRATA_CHECK(names.size() == 2 && names[1] == right);
    }
    for (const auto& name : names) {
        Workspace work;
        STRATA_OK(volume.OpenWorkspace(name, work));
        const auto&           expected = name == "a" ? kOther : kOld;
        Bytes                 data;
        std::vector<Snapshot> versions;
        STRATA_OK(work.GetVersions(versions));
        STRATA_CHECK(versions.size() == 1);
        STRATA_CHECK(
            work.Native().ReadFileVersion("/doc", versions.front().version_, data) == 0 &&
            data == expected);
        STRATA_OK(work.ReadFile("/doc", data));
        if (job == 6 && name == "a" && data == kPeer) {
            changed |= 2;
        } else if (job >= 3 && name == "b" && data == kNew) {
            changed |= 1;
        } else {
            STRATA_CHECK(data == expected);
        }
        STRATA_CHECK(work.Native().VerifyStorage() == 0);
        STRATA_OK(work.Shutdown());
    }
    STRATA_OK(volume.Shutdown());
    STRATA_CHECK(job != 4 || changed);
    return changed;
}

/**
 * @brief Interrupt one disposable child then recover twice with independent connections.
 * @param root Directory containing the closed control file.
 * @param trial Trial number within this shard.
 * @param random Reproducible delay generator.
 */
void Trial(const Path& root, unsigned trial, std::mt19937& random) {
    const auto path = root / "subject";
    STRATA_CHECK(std::filesystem::copy_file(root / "seed", path));
    const unsigned job   = trial % kJobs.size();
    const unsigned delay = random() % 36000;
    int            pair[2];
    STRATA_CHECK(pipe(pair) == 0);
    auto child = fork();
    STRATA_CHECK(child >= 0);
    if (!child) {
        close(pair[0]);
        Child(path, job, pair[1]);
        _exit(1);
    }
    close(pair[1]);
    char marker = 0;
    STRATA_CHECK(read(pair[0], &marker, 1) == 1 && marker == 'b');
    if ((trial / kJobs.size()) % 5 == 0) {
        STRATA_CHECK(read(pair[0], &marker, 1) == 1 && marker == 'a');
    } else {
        usleep(delay);
    }
    STRATA_CHECK(kill(child, SIGKILL) == 0);
    int status = 0;
    STRATA_CHECK(
        waitpid(child, &status, 0) == child && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
    if (marker != 'a') {
        const auto count = read(pair[0], &marker, 1);
        STRATA_CHECK(count == 0 || (count == 1 && marker == 'a'));
    }
    close(pair[0]);
    const auto changed = Recover(path, job);
    STRATA_CHECK(marker != 'a' || changed == (job == 6 ? 3U : 1U));
    STRATA_CHECK(Recover(path, job) == changed);
    std::printf("%u,%s,%u,%d,%u\n", trial, kJobs[job], delay, marker == 'a', changed);
    STRATA_CHECK(std::filesystem::remove(path));
}

}

/**
 * @brief Run a seeded controller against private copies of one multi-workspace file.
 * @param argc Argument count.
 * @param argv Trial count and seed.
 * @return Zero after each volume has been reopened twice.
 */
int main(int argc, char** argv) {
    STRATA_CHECK(argc == 3);
    const int count = std::atoi(argv[1]);
    STRATA_CHECK(count > 0 && count <= 100000);
    std::mt19937 random(std::strtoul(argv[2], nullptr, 10));
    const auto   root = std::filesystem::temp_directory_path() /
                        ("strata-ws-crash-" + std::to_string(std::random_device{}()));
    STRATA_CHECK(std::filesystem::create_directory(root));
    Seed(root / "seed");
    std::puts("trial,job,delay_us,acknowledged,new_state");
    for (int i = 0; i < count; ++i) {
        Trial(root, i, random);
    }
    STRATA_CHECK(std::filesystem::remove_all(root) > 0);
}
