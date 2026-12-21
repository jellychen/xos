/**
 * @file tee.cc
 * @brief Copies stdin to stdout and independently opened file destinations.
 */

#include "kernel/text.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/signal.h"
#include "user/include/stdlib.h"
#include "user/program-io.h"

/**
 * @brief Retains healthy destinations after individual open or write failures.
 */
int UserMain(int argc, char** argv, char**) noexcept {
    using namespace XOS::MiniOS::User;
    int first = 1;
    int flags = O_WRONLY | O_CREAT | O_TRUNC;
    while (first < argc && argv[first][0] == '-' && argv[first][1]) {
        const auto* option = argv[first++];
        if (XOS::MiniOS::Detail::MatchesText(option, "--")) {
            break;
        }
        while (*++option) {
            if (*option == 'a') {
                flags = O_WRONLY | O_CREAT | O_APPEND;
            } else if (*option == 'i') {
                signal(SIGINT, SIG_IGN);
            } else {
                static_cast<void>(Print(2, "usage: tee [-ai] [FILE...]\n"));
                return 2;
            }
        }
    }
    auto* files = static_cast<int*>(malloc(sizeof(int) * argc));
    if (!files) {
        return 1;
    }
    int status       = 0;
    files[first - 1] = 1;
    for (int i = first; i < argc; ++i) {
        files[i] = open(argv[i], flags, 0666u);
        if (files[i] < 0) {
            ReportPathError("tee", argv[i], errno);
            status = 1;
        }
    }
    char data[1024];
    for (;;) {
        const auto count = read(0, data, sizeof(data));
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            status |= count < 0;
            break;
        }
        for (int i = first - 1; i < argc; ++i) {
            if (files[i] >= 0 && !WriteAll(files[i], data, count)) {
                ReportPathError("tee", i < first ? "stdout" : argv[i], errno);
                close(files[i]);
                files[i] = -1;
                status   = 1;
            }
        }
    }
    for (int i = first; i < argc; ++i) {
        if (files[i] >= 0 && close(files[i])) {
            status = 1;
        }
    }
    free(files);
    return status;
}
