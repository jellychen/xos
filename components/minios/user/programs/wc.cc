/**
 * @file wc.cc
 * @brief Counts lines, words and bytes in the single-byte C locale.
 */

#include "kernel/text.h"
#include "user/include/ctype.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/program-io.h"

namespace {

using namespace XOS::MiniOS::User;

/**
 * @brief Emits selected fields in standard order and an optional operand label.
 * @return False if any write fails.
 */
bool Display(const uint64_t (&values)[3], unsigned mask, const char* name) noexcept {
    bool separator = false;
    for (unsigned i = 0; i < 3; ++i) {
        if (!(mask & (1u << i))) {
            continue;
        }
        if ((separator && !Print(1, " ")) || !PrintCount(1, values[i])) {
            return false;
        }
        separator = true;
    }
    return (!name || (Print(1, " ") && Print(1, name))) && Print(1, "\n");
}

}  // namespace

/**
 * @brief Preserves word state across chunks and totals all successfully read operands.
 */
int UserMain(int argc, char** argv, char**) noexcept {
    using XOS::MiniOS::Detail::MatchesText;
    int      index = 1;
    unsigned mask  = 0;
    while (index < argc && argv[index][0] == '-' && argv[index][1]) {
        const char* option = argv[index++];
        if (MatchesText(option, "--")) {
            break;
        }
        while (*++option) {
            switch (*option) {
            case 'l': mask |= 1; break;
            case 'w': mask |= 2; break;
            case 'c':
            case 'm': mask |= 4; break;
            default:  static_cast<void>(Print(2, "usage: wc [-lwcm] [FILE...]\n")); return 2;
            }
        }
    }
    mask                = mask ? mask : 7;
    const bool multiple = argc - index > 1;
    int        status   = 0;
    uint64_t   total[3]{};
    do {
        const char* path     = index == argc ? nullptr : argv[index];
        const bool  standard = !path || MatchesText(path, "-");
        const int   fd       = standard ? 0 : open(path, O_RDONLY);
        bool        word     = false;
        uint64_t    counts[3]{};
        char        data[1024];
        for (;;) {
            const auto length = fd < 0 ? -1 : read(fd, data, sizeof(data));
            if (length < 0 && fd >= 0 && errno == EINTR) {
                continue;
            }
            if (length < 0) {
                ReportPathError("wc", path ? path : "-", errno);
                status = 1;
                break;
            }
            if (!length) {
                for (unsigned i = 0; i < 3; ++i) {
                    total[i] += counts[i];
                }
                if (!Display(counts, mask, path)) {
                    status = 1;
                }
                break;
            }
            counts[2] += length;
            if (mask & 3) {
                for (ssize_t i = 0; i < length; ++i) {
                    const unsigned char byte = data[i];
                    counts[0] += byte == '\n';
                    const bool next = !isspace(byte);
                    counts[1] += next && !word;
                    word = next;
                }
            }
        }
        if (!standard && fd >= 0) {
            close(fd);
        }
    } while (++index < argc);
    if (multiple && !Display(total, mask, "total")) {
        return 1;
    }
    return status;
}
