/**
 * @file storage.h
 * @brief Minimal host storage primitives used by the engine.
 */

#ifndef STRATA_PLATFORM_STORAGE_H
#define STRATA_PLATFORM_STORAGE_H

#include <cstdint>
#include <cstdio>
#include <filesystem>

namespace XOS::Strata::Platform {

/**
 * @brief Flush a complete private export before making its final name visible.
 * @param file Borrowed writable stream which remains open after this call.
 * @return Zero or positive errno for a failed flush or durability barrier.
 */
[[nodiscard]] int SyncCopy(std::FILE* file);

/**
 * @brief Exclusively create an output file for a historical export.
 * @param path New host path supplied by the caller.
 * @return Owned binary file stream or null with errno set.
 */
[[nodiscard]] std::FILE* OpenCopy(const std::filesystem::path& path);

/**
 * @brief Query host space available to this user near the backing file.
 * @param file Host path to the single volume container.
 * @param bytes Receives the available host bytes.
 * @return Zero on success, or -1 with errno set.
 */
[[nodiscard]] int Available(const std::filesystem::path& file, std::int64_t& bytes);

}

#endif
