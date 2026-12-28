/**
 * @file ibl.cc
 * @brief Share read-only images while keeping selections and lighting window-local.
 */
#include "ibl.h"
#include "assets.h"
#include "common/files/util.h"
#include "include/core/SkData.h"
#include <algorithm>
#include <mutex>

namespace XOS::Sr3d::Detail {

/**
 * @brief Bound the lazy cache to the shipped catalog, never local user images.
 * @param index Bundled source index.
 * @return The filtered panorama, shared across windows and history entries.
 */
std::shared_ptr<const Panorama> BuiltinPanorama(int index) {
    static std::array<std::once_flag, kIblNames.size()>                  once;
    static std::array<std::shared_ptr<const Panorama>, kIblNames.size()> maps;
    std::call_once(once.at(index), [index] {
        maps[index] = Panorama::Load(FindAssets() / "ibl" / kIblNames[index], true);
    });
    return maps[index];
}

/**
 * @brief Decode a packaged miniature independently of the lighting worker.
 * @param index Bundled source index.
 * @return Shared thumbnail for this UI thread.
 */
sk_sp<SkImage> IblThumbnail(int index) {
    static thread_local std::array<sk_sp<SkImage>, kIblNames.size()> images;
    auto&                                                            image = images.at(index);
    if (!image) {
        auto path = FindAssets() / "ibl" / kIblNames[index];
        auto file = Common::ReadFile(path.replace_extension(".webp"), 1024 * 1024);
        if (file) {
            const auto& bytes = file.GetValue();
            image =
                SkImages::DeferredFromEncodedData(SkData::MakeWithCopy(bytes.data(), bytes.size()));
        }
    }
    return image;
}

/**
 * @brief Match only embedded presets by their stable packaged names.
 * @param source Selected image or null after clearing.
 * @return A valid catalog index or -1.
 */
int IblIndex(const std::shared_ptr<const Panorama>& source) {
    if (!source || !source->builtin_) {
        return -1;
    }
    const auto found = std::ranges::find(kIblNames, source->name_);
    return found == kIblNames.end() ? -1 : int(found - kIblNames.begin());
}

}
