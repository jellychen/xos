/**
 * @file receipt.cc
 * @brief Check acknowledged workspace versions after killing a separate writer process.
 */

#include "receipt-io.h"

#include <components/strata/fs/database/storage.h>
#include <components/strata/fs/dev-cxx.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace {

using namespace XOS::Strata;
using Dev::Status;
using Image = std::array<unsigned char, 4096>;

/**
 * @brief Exit without destructors if a test operation or comparison fails.
 * @param ok Required test condition.
 * @param line Source location.
 */
void Check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "Strata receipt failed at %d, errno %d\n", line, errno);
        std::_Exit(2);
    }
}

#define STRATA_CHECK(test) Check((test), __LINE__)

/**
 * @brief Write a full revision and obtain its confirmed snapshot ID.
 * @param workspace Default workspace shared with the file.
 * @param file Open writer.
 * @param value Expected generation byte.
 * @return Committed snapshot ID.
 */
long long Publish(Dev::Workspace& workspace, Dev::File& file, unsigned char value) {
    Image bytes;
    bytes.fill(value);
    std::size_t  written = 0;
    std::int64_t id      = 0;
    STRATA_CHECK(file.WriteAt(0, bytes, written) == Status::SUCCESS && written == bytes.size());
    STRATA_CHECK(workspace.CreateVersion(id) == Status::SUCCESS);
    return id;
}

/**
 * @brief Arm a single native boundary during a checked workspace operation.
 * @param workspace Open workspace with two confirmed reference images.
 * @param job Operation to exercise.
 * @param first First retained version.
 */
void Exercise(Dev::Workspace& workspace, std::string_view job, long long first) {
    ReceiptArm();
    if (job == "write" || job == "create") {
        STRATA_CHECK(
            workspace.WriteFile(job == "write" ? "/hello" : "/new", std::string(4096, 'c')) ==
            Status::SUCCESS);
    } else if (job == "mkdir") {
        STRATA_CHECK(workspace.CreateDirectory("/dir") == Status::SUCCESS);
    } else if (job == "rename") {
        STRATA_CHECK(workspace.Rename("/hello", "/moved") == Status::SUCCESS);
    } else if (job == "delete") {
        STRATA_CHECK(workspace.RemoveFile("/hello") == Status::SUCCESS);
    } else if (job == "copy") {
        STRATA_CHECK(workspace.CloneFile("/hello", "/new") == Status::SUCCESS);
    } else if (job == "shrink" || job == "zero") {
        STRATA_CHECK(workspace.Truncate("/hello", job == "zero" ? 0 : 251) == Status::SUCCESS);
    } else if (job == "batch") {
        STRATA_CHECK(workspace.Native().Batch([](Volume& volume) {
            const auto        fd = volume.Open("/hello", O_RDWR);
            const std::string payload(4096, 'c');
            STRATA_CHECK(fd >= 0 && volume.Write(fd, payload.data(), payload.size()) == 4096);
            STRATA_CHECK(volume.Close(fd) == 0);
            return volume.Mkdir("/dir");
        }) == 0);
    } else if (job == "compact") {
        STRATA_CHECK(workspace.Compact() == Status::SUCCESS);
    } else {
        std::vector<unsigned char> data;
        STRATA_CHECK(
            job == "read" && workspace.At(first).ReadFile("/hello", data) == Status::SUCCESS);
        STRATA_CHECK(data == std::vector<unsigned char>(4096, 'a'));
    }
    STRATA_CHECK(workspace.Flush() == Status::SUCCESS);
    ReceiptReport();
}

/**
 * @brief Require one whole before or after image, including all names and data.
 * @param workspace Freshly recovered workspace.
 * @param job Interrupted operation.
 * @return True if the new state was observed, false if the original survived.
 */
bool Inspect(Dev::Workspace& workspace, std::string_view job) {
    std::vector<std::string> names;
    STRATA_CHECK(workspace.List("/", names) == Status::SUCCESS);
    auto matches = [&](const char* path, int length, char value) {
        std::vector<unsigned char> bytes;
        STRATA_CHECK(workspace.ReadFile(path, bytes) == Status::SUCCESS);
        return bytes == std::vector<unsigned char>(length, value);
    };
    if (names == std::vector<std::string>{"hello"} && matches("/hello", 4096, 'b')) {
        return false;
    }
    if (job == "delete") {
        STRATA_CHECK(names.empty());
    } else if (job == "rename") {
        STRATA_CHECK(names == std::vector<std::string>{"moved"} && matches("/moved", 4096, 'b'));
    } else if (job == "create" || job == "copy") {
        STRATA_CHECK(names == std::vector<std::string>({"hello", "new"}));
        STRATA_CHECK(
            matches("/hello", 4096, 'b') && matches("/new", 4096, job == "create" ? 'c' : 'b'));
    } else if (job == "mkdir" || job == "batch") {
        STRATA_CHECK(names == std::vector<std::string>({"dir", "hello"}));
        STRATA_CHECK(matches("/hello", 4096, job == "batch" ? 'c' : 'b'));
        STRATA_CHECK(workspace.List("/dir", names) == Status::SUCCESS && names.empty());
    } else {
        STRATA_CHECK(names == std::vector<std::string>{"hello"});
        STRATA_CHECK(job == "write" || job == "zero" || job == "shrink");
        STRATA_CHECK(matches(
            "/hello",
            job == "write"  ? 4096
            : job == "zero" ? 0
                            : 251,
            job == "write" ? 'c' : 'b'));
    }
    return true;
}

}

/**
 * @brief Emit receipts to the controller or verify them after reopening.
 * @param argc Argument count including two or three confirmed snapshot IDs in read mode.
 * @param argv Executable, mode, private host directory and optional IDs.
 * @return Zero when every confirmed image and the live data are intact.
 */
int main(int argc, char** argv) {
    STRATA_CHECK(argc == 3 || argc == 5 || argc == 6);
    const char* job = std::getenv("STRATA_RECEIPT_JOB");
    if (job && std::string_view(argv[1]) == "write") {
        ReceiptInstall(StrataVfs());
    }
    Dev::WorkspaceVolume directory;
    Dev::Workspace       workspace;
    const auto           path = std::filesystem::path(argv[2]) / "volume";
    if (std::getenv("STRATA_TEST_WORKSPACES")) {
        STRATA_CHECK(directory.Open(path) == Status::SUCCESS);
        const bool create = std::string_view(argv[1]) == "write";
        STRATA_CHECK(
            (create ? directory.CreateWorkspace("test", workspace)
                    : directory.OpenWorkspace("test", workspace)) == Status::SUCCESS);
    } else {
        STRATA_CHECK(workspace.Open(path) == Status::SUCCESS);
    }
    if (std::string_view(argv[1]) == "write") {
        Dev::File file(workspace);
        STRATA_CHECK(file.Open("/hello", O_CREAT | O_EXCL | O_RDWR) == Status::SUCCESS);
        const auto first  = Publish(workspace, file, 'a');
        const auto second = Publish(workspace, file, 'b');
        std::printf("ready %lld %lld\n", first, second);
        std::fflush(stdout);
        STRATA_CHECK(std::getchar() == 'g');
        if (job) {
            STRATA_CHECK(file.Close() == Status::SUCCESS);
            Exercise(workspace, job, first);
            return 0;
        }
        const auto third = Publish(workspace, file, 'c');
        std::printf("confirmed %lld\n", third);
        std::fflush(stdout);

        /*
         * Only the controller may terminate the writer. Keep the descriptor open.
         */
        static_cast<void>(std::getchar());
        return 3;
    }

    STRATA_CHECK(std::string_view(argv[1]) == "read" && argc >= 5);
    std::vector<unsigned char> bytes;
    for (int index = 3; index < argc; ++index) {
        const auto view = workspace.At(std::atoll(argv[index]));
        STRATA_CHECK(view.ReadFile("/hello", bytes) == Status::SUCCESS);
        STRATA_CHECK(bytes == std::vector<unsigned char>(4096, 'a' + index - 3));
    }
    const bool changed = Inspect(workspace, job ? job : "write");
    STRATA_CHECK(argc != 6 || changed);
    STRATA_CHECK(
        workspace.VerifyStorage() == Status::SUCCESS && workspace.Shutdown() == Status::SUCCESS);
    std::puts(changed ? "new" : "old");
    return 0;
}
