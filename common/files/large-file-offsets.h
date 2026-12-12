/**
 * @file large-file-offsets.h
 * @brief Selects the large-file ABI for translation units using native file metadata.
 */

#ifndef COMMON_FILES_LARGE_FILE_OFFSETS_H
#define COMMON_FILES_LARGE_FILE_OFFSETS_H

// Include this private header before system or C++ library headers. On 32-bit glibc,
// the other ABI rejects large offsets or inode numbers even when only querying metadata.
#if defined(_AIX) && !defined(_LARGE_FILES) && !defined(__64BIT__)
#define _LARGE_FILES
#elif (defined(__linux__) || defined(__sun)) && !defined(_FILE_OFFSET_BITS)
#define _FILE_OFFSET_BITS 64
#endif

#endif  // COMMON_FILES_LARGE_FILE_OFFSETS_H
