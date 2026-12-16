/**
 * @file entry.cc
 * @brief Preserve Unicode paths from Explorer and avoid opening a console window.
 */

#include "../../biz/settings/files.h"

#include <vector>
#include <windows.h>
#include <shellapi.h>

/**
 * @brief Start the shared desktop session.
 * @param argc Argument count.
 * @param argv UTF-8 arguments including the executable.
 * @return Desktop exit code.
 */
int PocketFolderMain(int argc, char** argv);

/**
 * @brief Convert the native command line into stable UTF-8 argument buffers.
 * @return Desktop exit code.
 */
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int  count = 0;
    auto args  = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!args) {
        return 1;
    }
    std::vector<std::string> storage;
    std::vector<char*>       argv;
    storage.reserve(count);
    argv.reserve(count);
    for (int i = 0; i < count; ++i) {
        storage.push_back(XOS::PocketFolder::DisplayPath(std::filesystem::path(args[i])));
        argv.push_back(storage.back().data());
    }
    LocalFree(args);
    return PocketFolderMain(count, argv.data());
}
