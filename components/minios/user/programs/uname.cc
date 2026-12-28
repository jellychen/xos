/**
 * @file uname.cc
 * @brief Prints selected system identifiers in the standard field order.
 */

#include "user/include/string.h"
#include "user/include/sys/utsname.h"
#include "user/program-io.h"

namespace {

/**
 * @brief Parses grouped or repeated flags without reordering the output.
 * @param argc Number of arguments including the program name.
 * @param argv Null-terminated option vector.
 * @return Bit mask in system, node, release, version and machine order, or zero on error.
 */
[[nodiscard]] unsigned Fields(int argc, char** argv) noexcept {
    /*
     * Each position in the option string matches the field array in UserMain.
     */
    constexpr char options[] = "snrvm";
    unsigned       selected  = 0;
    for (int i = 1; i < argc; ++i) {
        const char* arg = argv[i];
        if (!strcmp(arg, "--") && i + 1 == argc) {
            break;
        }
        if (arg[0] != '-' || !arg[1]) {
            return 0;
        }
        for (++arg; *arg; ++arg) {
            if (*arg == 'a') {
                selected = (1u << (sizeof(options) - 1)) - 1;
                continue;
            }
            const char* option = strchr(options, *arg);
            if (!option) {
                return 0;
            }
            selected |= 1u << (option - options);
        }
    }
    return selected ? selected : 1;
}

}  // namespace

/**
 * @brief Emits one space-separated line from a single system identity snapshot.
 * @param argc Number of arguments including the program name.
 * @param argv Borrowed argument vector.
 * @param envp Unused inherited environment.
 * @return Zero on success, one on a system or output error or two on invalid input.
 */
int UserMain(int argc, char** argv, [[maybe_unused]] char** envp) noexcept {
    using XOS::MiniOS::User::Print;

    /*
     * Validate every flag before reading the record or writing a partial line.
     */
    const unsigned selected = Fields(argc, argv);
    if (!selected) {
        static_cast<void>(Print(STDERR_FILENO, "usage: uname [-amnrsv]\n"));
        return 2;
    }
    utsname record;
    if (uname(&record)) {
        static_cast<void>(Print(STDERR_FILENO, "uname: system query failed\n"));
        return 1;
    }

    /*
     * Omit separators for fields not requested by the caller.
     */
    const char* values[]{
        record.sysname, record.nodename, record.release, record.version, record.machine};
    bool     separated = false;
    unsigned bit       = 1;
    for (const char* value : values) {
        if (selected & bit) {
            if ((separated && !Print(STDOUT_FILENO, " ")) || !Print(STDOUT_FILENO, value)) {
                return 1;
            }
            separated = true;
        }
        bit <<= 1;
    }
    return Print(STDOUT_FILENO, "\n") ? 0 : 1;
}
