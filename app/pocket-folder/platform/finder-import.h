/**
 * @file finder-import.h
 * @brief Copy a local Finder selection into a live Strata directory.
 */

#ifndef APP_POCKET_FOLDER_PLATFORM_FINDER_IMPORT_H
#define APP_POCKET_FOLDER_PLATFORM_FINDER_IMPORT_H

#include <components/strata/fs/dev-cxx.h>
#include <filesystem>
#include <vector>

namespace XOS::PocketFolder::Platform {

/**
 * @brief Read local items without following links and publish exclusive files in bounded groups.
 * @param workspace Live directory lease, retained by the transfer worker.
 * @param folder Absolute destination inside that workspace.
 * @param sources Selected local files and directories.
 * @param backing Volume file excluded from the copy, including hard links.
 * @param driver Active private mount root, or empty when disconnected.
 * @return First error. Earlier committed groups and all source items remain intact.
 */
[[nodiscard]] Strata::Dev::Status ImportFinderItems(
    Strata::Dev::Workspace&                   workspace,
    const std::string&                        folder,
    const std::vector<std::filesystem::path>& sources,
    const std::filesystem::path&              backing,
    const std::filesystem::path&              driver);

}  // namespace XOS::PocketFolder::Platform

#endif
