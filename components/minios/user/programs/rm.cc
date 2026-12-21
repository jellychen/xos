/**
 * @file rm.cc
 * @brief Unlinks non-directory operands without following symbolic links.
 */

#include "kernel/text.h"
#include "user/include/errno.h"
#include "user/program-io.h"

/**
 * @brief Handles missing operands with -f and continues after individual errors.
 */
int UserMain(int argc, char** argv, char**) noexcept {
    using namespace XOS::MiniOS::User;
    using XOS::MiniOS::Detail::MatchesText;
    int  index = 1;
    bool force = false;
    while (index < argc && argv[index][0] == '-' && argv[index][1]) {
        const char* option = argv[index++];
        if (MatchesText(option, "--")) {
            break;
        }
        if (!MatchesText(option, "-f")) {
            static_cast<void>(Print(2, "usage: rm [-f] [--] FILE...\n"));
            return 2;
        }
        force = true;
    }
    if (index == argc && !force) {
        static_cast<void>(Print(2, "usage: rm [-f] [--] FILE...\n"));
        return 2;
    }
    int status = 0;
    for (; index < argc; ++index) {
        if (unlink(argv[index]) && !(force && errno == ENOENT)) {
            ReportPathError("rm", argv[index], errno);
            status = 1;
        }
    }
    return status;
}
