/**
 * @file stdio.h
 * @brief Native byte streams, descriptor ownership and filesystem operations.
 */

#ifndef MINIOS_USER_STDIO_H
#define MINIOS_USER_STDIO_H

#include "user/include/features.h"

#include "user/include/file-position.h"
#include "user/include/sys/types.h"

#include <stdarg.h>

#define EOF (-1)
#define BUFSIZ 512
#define _IOFBF 0
#define _IOLBF 1
#define _IONBF 2
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

typedef struct MiniOSFile FILE;

MINIOS_POSIX_BEGIN

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_stdio

/**
 * @brief Process standard streams, initially bound to descriptors zero through two.
 */
extern FILE* const MiniOSInput;
extern FILE* const MiniOSOutput;
extern FILE* const MiniOSDiagnostic;

#define stdin MiniOSInput
#define stdout MiniOSOutput
#define stderr MiniOSDiagnostic

/**
 * @brief Opens a new stream or returns null with errno set.
 */
FILE* fopen(const char* path, const char* mode) MINIOS_POSIX_NOEXCEPT;

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_memstream
/**
 * @brief Opens a bounded byte buffer without a file descriptor.
 * @param buffer Borrowed storage, or null for an internally owned update buffer.
 * @param capacity Buffer size in bytes.
 * @param mode Read, write or append mode with optional update and binary flags.
 * @return New stream or null on error.
 */
FILE* fmemopen(void* buffer, size_t capacity, const char* mode) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Opens a growable byte output stream.
 * @param output Receives the buffer after flush or close. Free it after closing.
 * @param size Receives the published length excluding the final null.
 * @return New stream or null, leaving both outputs unchanged on failure.
 */
FILE* open_memstream(char** output, size_t* size) MINIOS_POSIX_NOEXCEPT;
#endif

/**
 * @brief Adopts the descriptor only on success, preserving contents and offset.
 */
FILE* fdopen(int fd, const char* mode) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Flushes and consumes the stream even when the descriptor reports an error.
 */
int fclose(FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Replaces the descriptor, closing the original even if the new path fails.
 */
FILE* freopen(const char* path, const char* mode, FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Synchronizes a stream or all open streams when given null.
 */
int fflush(FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Borrows the descriptor without transferring ownership.
 */
int fileno(FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Acquires recursive ownership for a group of operations.
 */
void flockfile(FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Attempts recursive ownership and returns nonzero on contention.
 */
int ftrylockfile(FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Releases one acquisition by the owning thread.
 */
void funlockfile(FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Selects buffering before I/O, borrowing supplied storage until close.
 */
int setvbuf(FILE* stream, char* buffer, int mode, size_t size) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Borrows BUFSIZ bytes or disables buffering for null.
 */
void setbuf(FILE* stream, char* buffer) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reports the sticky end-of-file indicator.
 */
int feof(FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reports the sticky error indicator.
 */
int ferror(FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Clears both sticky indicators without changing position.
 */
void clearerr(FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Moves by a signed byte offset and clears EOF on success.
 */
int fseeko(FILE* stream, off_t offset, int whence) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Positions the stream relative to the specified origin.
 */
int fseek(FILE* stream, long offset, int whence) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Returns the logical byte position or -1 with errno set.
 */
off_t ftello(FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reports the logical offset including pending output.
 */
long ftell(FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Stores the current position only on success.
 */
int fgetpos(FILE* stream, fpos_t* position) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Restores a saved byte position.
 */
int fsetpos(FILE* stream, const fpos_t* position) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Returns to the beginning and clears the error indicator.
 */
void rewind(FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads an unsigned byte or EOF under caller synchronization.
 */
int getc_unlocked(FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads an unsigned byte or EOF.
 */
int fgetc(FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads one byte with implicit locking.
 */
int getc(FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads one byte from standard input.
 */
int getchar(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads standard input with caller synchronization.
 */
int getchar_unlocked(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Pushes back one unsigned byte and clears EOF on success.
 */
int ungetc(int byte, FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Writes one byte under caller synchronization.
 */
int putc_unlocked(int byte, FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Writes one byte and returns its unsigned value or EOF.
 */
int fputc(int byte, FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Writes one byte with implicit locking.
 */
int putc(int byte, FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Writes one byte to standard output.
 */
int putchar(int byte) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Writes standard output with caller synchronization.
 */
int putchar_unlocked(int byte) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads an array and returns the number of complete elements.
 */
size_t fread(void* data, size_t size, size_t count, FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Writes an array and returns the number of complete elements.
 */
size_t fwrite(const void* data, size_t size, size_t count, FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads through newline or size minus one, preserving the destination on empty EOF.
 */
char* fgets(char* text, int size, FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Writes a string excluding the terminator and returns EOF on error.
 */
int fputs(const char* text, FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Writes the string and newline under one standard output acquisition.
 */
int puts(const char* text) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Grows a caller-owned string and returns its byte length including a delimiter.
 */
ssize_t getdelim(char** line, size_t* capacity, int delimiter, FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads through a newline and returns the byte length excluding the final NUL.
 */
ssize_t getline(char** line, size_t* capacity, FILE* stream) MINIOS_POSIX_NOEXCEPT;

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_scanf
/**
 * @brief Reads formatted fields from standard input.
 * @param format Conversion directives and literals in the C locale.
 * @return Assignment count, or EOF for an input failure before a conversion.
 */
int scanf(const char* format, ...) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads formatted fields from standard input.
 * @param format Conversion directives and literals in the C locale.
 * @param arguments Destination pointers in format order.
 * @return Assignment count, or EOF for an input failure before a conversion.
 */
int vscanf(const char* format, va_list arguments) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads formatted fields from a locked byte stream.
 * @param stream Live readable stream.
 * @param format Conversion directives and literals in the C locale.
 * @return Assignment count, or EOF for an input failure before a conversion.
 */
int fscanf(FILE* stream, const char* format, ...) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads formatted fields from a locked byte stream.
 * @param stream Live readable stream.
 * @param format Conversion directives and literals in the C locale.
 * @param arguments Destination pointers in format order.
 * @return Assignment count, or EOF for an input failure before a conversion.
 */
int vfscanf(FILE* stream, const char* format, va_list arguments) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads formatted fields from a byte string.
 * @param text Null-terminated input, retained by the caller.
 * @param format Conversion directives and literals in the C locale.
 * @return Assignment count, or EOF for an input failure before a conversion.
 */
int sscanf(const char* text, const char* format, ...) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads formatted fields from a byte string.
 * @param text Null-terminated input, retained by the caller.
 * @param format Conversion directives and literals in the C locale.
 * @param arguments Destination pointers in format order.
 * @return Assignment count, or EOF for an input failure before a conversion.
 */
int vsscanf(const char* text, const char* format, va_list arguments) MINIOS_POSIX_NOEXCEPT;
#endif

/**
 * @brief Formats to standard output under one stream lock.
 */
int printf(const char* format, ...) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Uses a variable argument list. Formats to standard output under one stream lock.
 */
int vprintf(const char* format, va_list arguments) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Formats to a stream without interleaving another writer.
 */
int fprintf(FILE* stream, const char* format, ...) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Uses a variable argument list. Formats to a stream without interleaving another writer.
 */
int vfprintf(FILE* stream, const char* format, va_list arguments) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Formats directly to a borrowed writable descriptor.
 */
int dprintf(int fd, const char* format, ...) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Uses a variable argument list. Formats directly to a borrowed writable descriptor.
 */
int vdprintf(int fd, const char* format, va_list arguments) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Returns the required byte count even if the output is truncated.
 */
int snprintf(char* data, size_t capacity, const char* format, ...) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Uses a variable argument list. Returns the required byte count even if the output is
 * truncated.
 */
int vsnprintf(char* data, size_t capacity, const char* format, va_list arguments)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Formats into a caller-provided array large enough for the result and terminator.
 */
int sprintf(char* data, const char* format, ...) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Uses a variable argument list. Formats into a caller-provided array large enough for the
 * result and terminator.
 */
int vsprintf(char* data, const char* format, va_list arguments) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Allocates a terminated result owned by the caller on success.
 */
int asprintf(char** result, const char* format, ...) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Uses a variable argument list. Allocates a terminated result owned by the caller on
 * success.
 */
int vasprintf(char** result, const char* format, va_list arguments) MINIOS_POSIX_NOEXCEPT;

#endif

/**
 * @brief Renames a file or directory within the mounted filesystem.
 * @param old_path Current pathname.
 * @param new_path Replacement pathname.
 * @return Zero or -1 with errno set.
 */
int rename(const char* old_path, const char* new_path) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Renames a file or directory using independent directory bases.
 * @param old_dirfd Existing name's directory descriptor or AT_FDCWD.
 * @param old_path Existing pathname.
 * @param new_dirfd Destination directory descriptor or AT_FDCWD.
 * @param new_path Replacement pathname.
 * @return Zero or -1 with errno set.
 */
int renameat(int old_dirfd, const char* old_path, int new_dirfd, const char* new_path)
    MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
