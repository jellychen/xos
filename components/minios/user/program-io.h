/**
 * @file program-io.h
 * @brief Small descriptor I/O helpers shared by the shipped static executables.
 */

#ifndef MINIOS_USER_PROGRAM_IO_H
#define MINIOS_USER_PROGRAM_IO_H

#include "user/decimal.h"
#include "user/include/unistd.h"

#include <stdint.h>

namespace XOS::MiniOS::User {

/**
 * @brief Writes an entire buffer, retrying partial writes.
 * @param fd Open output descriptor.
 * @param bytes Borrowed data.
 * @param count Length in bytes.
 * @return True when every byte was written.
 */
[[nodiscard]] inline bool WriteAll(int fd, const char* bytes, size_t count) noexcept {
    size_t sent = 0;
    while (sent < count) {
        const ssize_t size = write(fd, bytes + sent, count - sent);
        if (size <= 0) {
            return false;
        }
        sent += size;
    }
    return true;
}

/**
 * @brief Writes NUL-terminated text to the chosen descriptor.
 * @param fd Open output descriptor.
 * @param text Borrowed NUL-terminated bytes.
 * @return True when every byte was written.
 */
[[nodiscard]] inline bool Print(int fd, const char* text) noexcept {
    size_t length = 0;
    while (text[length] != '\0') {
        ++length;
    }
    return WriteAll(fd, text, length);
}

/**
 * @brief Writes an unsigned count in decimal.
 * @param fd Open output descriptor.
 * @param value Value to display.
 * @return True if the full decimal representation was written.
 */
[[nodiscard]] inline bool PrintCount(int fd, uint64_t value) noexcept {
    char  digits[21];
    char* end  = digits + sizeof(digits);
    char* next = end;
    do {
        *--next = static_cast<char>('0' + Detail::PopDigit(value));
    } while (value != 0);
    return WriteAll(fd, next, end - next);
}

/**
 * @brief Reports a filesystem utility failure with its original POSIX error.
 * @param utility Executable name.
 * @param path Filesystem path involved in the error.
 * @param error Saved errno value.
 */
inline void ReportPathError(const char* utility, const char* path, int error) noexcept {
    static_cast<void>(Print(STDERR_FILENO, utility));
    static_cast<void>(Print(STDERR_FILENO, ": "));
    static_cast<void>(Print(STDERR_FILENO, path));
    static_cast<void>(Print(STDERR_FILENO, " (errno "));
    static_cast<void>(PrintCount(STDERR_FILENO, error));
    static_cast<void>(Print(STDERR_FILENO, ")\n"));
}

}  // namespace XOS::MiniOS::User

#endif
