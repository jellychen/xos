/**
 * @file mv.cc
 * @brief Moves one filesystem entry with the POSIX rename operation.
 */

#include "kernel/text.h"
#include "user/include/errno.h"
#include "user/include/stdio.h"
#include "user/include/sys/stat.h"
#include "user/program-io.h"

namespace {

/**
 * @brief Joins a destination directory and the source's last name component.
 * @param source Original pathname.
 * @param directory Existing destination directory.
 * @param output Writable joined-path storage.
 * @return True if the complete destination fits.
 */
bool MoveInto(const char* source, const char* directory, char (&output)[256]) noexcept {
    size_t length = 0;
    while (directory[length] != '\0') {
        ++length;
    }

    /*
     * Ignore the source path's trailing separators when taking its basename.
     */
    const char* end = source;
    while (*end != '\0') {
        ++end;
    }
    while (end > source && end[-1] == '/') {
        --end;
    }
    const char* name = end;
    while (name > source && name[-1] != '/') {
        --name;
    }
    const size_t count = end - name;
    if (count == 0 || length + 1 + count >= sizeof(output)) {
        return false;
    }
    XOS::MiniOS::Detail::CopyText(output, directory);
    if (length == 0 || output[length - 1] != '/') {
        output[length++] = '/';
    }
    for (size_t index = 0; index < count; ++index) {
        output[length++] = name[index];
    }
    output[length] = '\0';
    return true;
}

}  // namespace

/**
 * @brief Moves the source to a path or into an existing directory.
 * @param argc Argument count.
 * @param argv Argument strings.
 * @param envp Inherited environment.
 * @return Zero on success or a utility error status.
 */
int UserMain(int argc, char** argv, char** envp) noexcept {
    using XOS::MiniOS::User::Print;
    using XOS::MiniOS::User::ReportPathError;
    static_cast<void>(envp);

    if (argc != 3) {
        static_cast<void>(Print(STDERR_FILENO, "usage: mv SOURCE DESTINATION\n"));
        return 2;
    }

    char        joined[256];
    struct stat info;
    const char* destination = argv[2];
    if (stat(destination, &info) == 0 && S_ISDIR(info.st_mode)) {
        if (!MoveInto(argv[1], destination, joined)) {
            ReportPathError("mv", destination, ENAMETOOLONG);
            return 1;
        }
        destination = joined;
    }
    if (rename(argv[1], destination) != 0) {
        ReportPathError("mv", destination, errno);
        return 1;
    }

    return 0;
}
