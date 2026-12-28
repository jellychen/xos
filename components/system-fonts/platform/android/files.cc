/**
 * @file files.cc
 * @brief Collects Android and Wear OS font files from installed partitions and the NDK.
 */

#include "../files.h"

#if defined(__ANDROID__) && __ANDROID_API__ >= 29
#include <memory>

#include <android/font.h>
#include <android/system_fonts.h>
#endif

namespace XOS::SystemFonts::Detail {

/**
 * @brief Discovers OEM fonts and system font updates accessible to the application.
 * @return Owned file paths, including partition fonts on older releases.
 * @throws std::bad_alloc If native paths cannot be retained.
 */
Files Discover() {
    /*
     * Static partitions also contain fonts outside the configured fallback chains.
     */
    Files files;
    for (const auto* root :
         {"/system/fonts", "/product/fonts", "/vendor/fonts", "/system_ext/fonts", "/odm/fonts"}) {
        Scan(files, root);
    }

#if defined(__ANDROID__) && __ANDROID_API__ >= 29
    /*
     * The NDK also sees updated fonts outside those directories. Copy each borrowed path
     * before closing its font handle, then close the iterator on every exit.
     */
    std::unique_ptr<ASystemFontIterator, decltype(&ASystemFontIterator_close)> iterator(
        ASystemFontIterator_open(), ASystemFontIterator_close);
    if (iterator) {
        while (auto* next = ASystemFontIterator_next(iterator.get())) {
            /*
             * The iterator transfers ownership of each returned font to this scope.
             */
            std::unique_ptr<AFont, decltype(&AFont_close)> font(next, AFont_close);
            files.emplace(AFont_getFontFilePath(font.get()));
        }
    }
#endif
    return files;
}

}
