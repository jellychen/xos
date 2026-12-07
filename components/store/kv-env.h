/**
 * @file kv-env.h
 * @brief Declares the filesystem services used by the local store.
 */

#ifndef NXR_COMPONENTS_STORE_KV_ENV_H
#define NXR_COMPONENTS_STORE_KV_ENV_H

#include <filesystem>
#include <string>

namespace leveldb {

class Env;

}  // namespace leveldb

namespace XOS::Detail {

/**
 * @brief Encode a native path for the target's LevelDB filesystem environment.
 * @param path A native filesystem path.
 * @return UTF-8 on Windows and native path bytes on POSIX.
 */
[[nodiscard]] std::string StorePathName(const std::filesystem::path& path);

/**
 * @brief Access the filesystem adapter shared by the local stores in this process.
 * @return A borrowed LevelDB environment safe to use across database and worker threads.
 */
[[nodiscard]] leveldb::Env& GetLocalStoreEnv();

}  // namespace XOS::Detail

#endif
