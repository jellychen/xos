/**
 * @file files.cc
 * @brief Discovers OpenHarmony and HarmonyOS system typefaces.
 */

#include "../files.h"

namespace XOS::SystemFonts::Detail {

/**
 * @brief Visits system images and device-specific font partitions.
 * @return Owned candidates from accessible directories.
 * @throws std::bad_alloc If native paths cannot be retained.
 */
Files Discover() {
    /*
     * Product images can supply additional scripts and manufacturer fonts.
     */
    Files files;
    Scan(files, "/system/fonts");
    Scan(files, "/system/etc/fonts");
    Scan(files, "/product/fonts");
    Scan(files, "/vendor/fonts");
    return files;
}

}
