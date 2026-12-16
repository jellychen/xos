/**
 * @file mount-folder.cc
 * @brief Host a local Strata volume in an existing empty macOS directory until ejection.
 */

#include <components/strata/fs/dev.h>
#include <components/strata/platform/mount.h>

#include <cstdio>
#include <cstring>
#include <string_view>
#include <sys/stat.h>

namespace {

using namespace XOS::Strata;

/**
 * @brief Report a filesystem error while retaining the native reason.
 * @param operation Failed operation.
 * @param error Saved errno from the failing call.
 * @return Nonzero process status.
 */
int Failure(const char* operation, int error) {
    std::fprintf(stderr, "%s failed (%d) %s\n", operation, error, std::strerror(error));
    return 1;
}

}

/**
 * @brief Attach an exclusive volume, serve it until unmount and confirm durable shutdown.
 * @param argc Argument count including the optional backend selector.
 * @param argv Host file and empty mount directory, both absolute, optionally followed by --log or
 * --sqlite, or --workspaces for an entire directory.
 * @return Zero on clean ejection and nonzero on setup or storage failure.
 */
int main(int argc, char** argv) {
    const auto format = argc == 4 ? std::string_view(argv[3]) : std::string_view{};
    if ((argc != 3 && argc != 4) ||
        (argc == 4 && format != "--log" && format != "--sqlite" && format != "--workspaces") ||
        argv[1][0] != '/' || argv[2][0] != '/') {
        std::fputs(
            "Usage: strata_mount_folder /path/work.strata /empty/folder "
            "[--log|--sqlite|--workspaces]\n",
            stderr);
        return 2;
    }

    /*
     * Create the backing file privately. Namespace replies must survive a server restart.
     */
    umask(0077);
    if (format == "--workspaces") {
        Dev::WorkspaceVolume directory;
        if (directory.Open(argv[1]) != Dev::Status::SUCCESS) {
            return Failure("Open", errno);
        }
        Platform::MountSession session(directory, argv[2]);
        const auto             result = session.Mount();
        const auto             error  = errno;
        if (directory.Shutdown() != Dev::Status::SUCCESS) {
            return Failure("Shutdown", errno);
        }
        return result != Dev::Status::SUCCESS ? Failure("Mount", error) : 0;
    }
    Options options;
    options.metadata_batch_size_ = 1;
    if (format == "--sqlite") {
        options.metadata_backend_ = MetadataBackend::SQLITE;
    } else if (format == "--log") {
        options.metadata_backend_ = MetadataBackend::LOG;
    }
    Volume volume;
    if (volume.Attach(argv[1], options) < 0) {
        return Failure("Attach", errno);
    }

    /*
     * Mount runs the server on this thread. Never abandon a deferred shutdown error.
     */
    Platform::MountSession session(volume, argv[2]);
    const auto             result = session.Mount();
    const auto             error  = errno;
    if (volume.Shutdown() < 0) {
        return Failure("Shutdown", errno);
    }
    return result != Dev::Status::SUCCESS ? Failure("Mount", error) : 0;
}
