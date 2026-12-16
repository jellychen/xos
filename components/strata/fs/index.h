/**
 * @file index.h
 * @brief Persistent basename index maintained in the same transaction as each path.
 */

#ifndef STRATA_FS_INDEX_H
#define STRATA_FS_INDEX_H

#include "engine.h"

namespace XOS::Strata::Detail {

/**
 * @brief Invalidate cached content and update the live name index.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param present Whether the path belongs in the current directory listing.
 * @param unchanged True for content edits that preserve the existing name and parent.
 */
void Index(Engine& engine, const std::string& path, bool present, bool unchanged);

#ifndef STRATA_NO_SEARCH
/**
 * @brief Rebuild trigram rows after opening a volume written without the search module.
 * @param engine Exclusive writer.
 */
void RebuildTokens(Engine& engine);
#endif

/**
 * @brief Find current basenames matching a substring under a directory with ASCII case folding.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param term UTF-8 basename fragment, empty to match all names.
 * @param matches Receives matching absolute paths in bytewise order.
 * @param limit Maximum result count, zero for an empty result.
 */
void Search(
    Engine&                   engine,
    const std::string&        path,
    const std::string&        term,
    std::vector<std::string>& matches,
    std::size_t               limit);
}

#endif
