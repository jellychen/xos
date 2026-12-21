/**
 * @file symlink-check.c
 * @brief Check symbolic links through the native runtime or an unmodified musl.
 */

#if defined(MINIOS_NATIVE_POSIX)
#include "user/include/dirent.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/stdio.h"
#include "user/include/sys/stat.h"
#include "user/include/unistd.h"
#else
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

static int same(const char* left, const char* right) {
    while (*left && *left == *right) {
        ++left;
        ++right;
    }
    return *left == *right;
}

static void report(const char* text) {
    size_t size = 0;
    while (text[size] != '\0') {
        ++size;
    }
    (void)write(STDOUT_FILENO, text, size);
}

static int verify_saved(void) {
    char      value[3] = {0};
    const int file     = open("/links/current", O_RDONLY);
    if (file < 0 || read(file, value, 2) != 2 || close(file) != 0 || !same(value, "ok")) {
        return 1;
    }
#if defined(MINIOS_NATIVE_POSIX)
    struct stat link;
    if (lstat("/links/empty", &link) || !S_ISLNK(link.st_mode) || link.st_size ||
        readlink("/links/empty", value, 2) != 0 || !same(value, "ok") ||
        stat("/links/empty", &link) != -1 || errno != ENOENT) {
        return 2;
    }
#endif
    report("symlink: recovered target and file data after restart\n");
    return 0;
}

static int check_links(void) {
    struct stat status;
    char        buffer[16] = "................";
    if (mkdir("/links", 0700) != 0 || mkdir("/links/backing", 0700) != 0) {
        return 1;
    }
    const int base = open("/links", O_RDONLY | O_DIRECTORY);
    if (base < 0 || symlinkat("backing/value", base, "current") != 0 ||
        readlinkat(base, "current", buffer, 7) != 7 || buffer[7] != '.' || buffer[0] != 'b' ||
        buffer[6] != 'g' || fstatat(base, "current", &status, AT_SYMLINK_NOFOLLOW) != 0 ||
        !S_ISLNK(status.st_mode) || status.st_size != 13 || stat("/links/current", &status) != -1 ||
        errno != ENOENT) {
        return 2;
    }

    const int created = openat(base, "current", O_CREAT | O_RDWR, 0600);
    if (created < 0 || write(created, "ok", 2) != 2 || stat("/links/backing/value", &status) != 0 ||
        !S_ISREG(status.st_mode) ||
        openat(base, "current", O_CREAT | O_EXCL | O_RDWR, 0600) != -1 || errno != EEXIST ||
        openat(base, "current", O_RDONLY | O_NOFOLLOW) != -1 || errno != ELOOP ||
        readlink("/links/backing/value", buffer, sizeof(buffer)) != -1 || errno != EINVAL) {
        return 3;
    }

    if (symlink("/links", "/alias") != 0 || stat("/alias/backing/../current", &status) != 0 ||
        status.st_size != 2 || lstat("/alias/", &status) != 0 || !S_ISDIR(status.st_mode) ||
        rmdir("/alias/") != -1 || errno != ENOTDIR || rename("/alias", "/moved") != 0 ||
        unlink("/moved") != 0 || stat("/links", &status) != 0 || !S_ISDIR(status.st_mode)) {
        return 4;
    }
    if (symlink("/bin", "/system-link") != 0 || stat("/system-link/echo", &status) != 0 ||
        !S_ISREG(status.st_mode) || symlink("/missing", "/system-link/new") != -1 ||
        errno != EROFS || unlink("/system-link") != 0) {
        return 5;
    }
    if (symlink("cycle-b", "/links/cycle-a") != 0 || symlink("cycle-a", "/links/cycle-b") != 0 ||
        stat("/links/cycle-a", &status) != -1 || errno != ELOOP ||
        unlinkat(base, "cycle-a", 0) != 0 || unlinkat(base, "cycle-b", 0) != 0) {
        return 6;
    }

    DIR* entries = opendir("/links");
    int  found   = 0;
    if (entries == NULL) {
        return 7;
    }
    for (struct dirent* entry; (entry = readdir(entries)) != NULL;) {
        found |= entry->d_type == DT_LNK && same(entry->d_name, "current");
    }
    if (!found || closedir(entries) != 0 || close(base) != 0 ||
#if defined(MINIOS_NATIVE_POSIX)
        symlink("", "/links/empty") ||
#endif
        fsync(created) != 0 || close(created) != 0) {
        return 7;
    }
    report("symlink: lookup, dangling creation, mount, loops and metadata OK\n");
    return 0;
}

int main(int argc, char** argv) {
    const int result = argc == 2 && same(argv[1], "reload") ? verify_saved() : check_links();
    if (result != 0) {
        char failure[]               = "symlink: failed at stage 0\n";
        failure[sizeof(failure) - 3] = (char)('0' + result);
        report(failure);
    }
    return result;
}

#if defined(MINIOS_NATIVE_POSIX)
_Noreturn void _start(int argc, char** argv, char** environment) {
    (void)environment;
    _exit(main(argc, argv));
}
#endif
