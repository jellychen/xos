/**
 * @file files.cc
 * @brief Searches the visible filesystem on sandboxed and unclassified targets.
 */

#include "../files.h"

namespace XOS::SystemFonts::Detail {

/**
 * @brief Reads only explicitly exposed or preloaded font directories.
 * @return Owned candidates, empty when the runtime exposes no font files.
 * @throws std::bad_alloc If native paths cannot be retained.
 */
Files Discover() {
    /*
     * A browser or WASI guest can access mounted files only within its own namespace.
     */
    Files files;
    Scan(files, "/fonts");
    Scan(files, "/usr/share/fonts");
    return files;
}

}
