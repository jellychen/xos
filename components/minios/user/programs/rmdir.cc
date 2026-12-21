/**
 * @file rmdir.cc
 * @brief Removes empty directories and optionally their empty parents.
 */

#include "kernel/text.h"
#include "user/include/errno.h"
#include "user/include/string.h"
#include "user/program-io.h"

/**
 * @brief Removes children before parents, stopping each chain at the first failure.
 */
int UserMain(int argc, char** argv, char**) noexcept {
    using namespace XOS::MiniOS::User;
    using XOS::MiniOS::Detail::MatchesText;
    const bool parents = argc > 1 && MatchesText(argv[1], "-p");
    int        index   = parents ? 2 : 1;
    if (index < argc && MatchesText(argv[index], "--")) {
        ++index;
    }
    if (index == argc) {
        static_cast<void>(Print(2, "usage: rmdir [-p] DIRECTORY...\n"));
        return 2;
    }
    int status = 0;
    for (; index < argc; ++index) {
        char* path = argv[index];
        for (;;) {
            if (rmdir(path)) {
                ReportPathError("rmdir", path, errno);
                status = 1;
                break;
            }
            if (!parents) {
                break;
            }
            auto* end = path + strlen(path);
            while (end > path && end[-1] == '/') {
                --end;
            }
            while (end > path && end[-1] != '/') {
                --end;
            }
            while (end > path && end[-1] == '/') {
                --end;
            }
            if (end == path) {
                break;
            }
            *end = 0;
        }
    }
    return status;
}
