/**
 * @file assets.cc
 * @brief Loads the immutable desktop resources on the main thread.
 */

#include "assets.h"
#include "app/sr3d/model/sculpt-matcap.h"
#include "languages.h"

#include "common/files/util.h"
#include "common/format/format.h"
#include "components/ui/intl/localization-manager.h"

#include "include/core/SkData.h"

#include <array>
#include <iostream>
#include <unordered_map>
#include <vector>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Read a bundled resource under the per-asset memory limit.
 * @param directory One of the fixed package folders.
 * @param file Local filename including extension.
 * @return Resource bytes owned by the caller, empty on failure.
 */
std::vector<std::uint8_t> ReadAsset(std::string_view directory, const std::string& file) {
    /*
     * Keep lookup independent of the language and native path encoding.
     */
    static const auto kRoot  = FindAssets();
    const auto        path   = kRoot / directory / file;
    auto              result = Common::ReadFile(path, 16 * 1024 * 1024);
    if (!result) {
        std::cerr << "Cannot read " << path << '\n';
        return {};
    }
    return std::move(result).GetValue();
}

}

/**
 * @brief Replace all strings together so a failed reload keeps the previous locale.
 * @param locale Catalog ID to activate.
 * @return Whether the new catalog is available.
 */
bool SetLanguage(std::string_view locale) {
    /*
     * Use one directory for both scripts of Chinese and the remaining languages.
     */
    const auto                                           directory = FindAssets() / "strings";
    std::array<std::filesystem::path, kLanguages.size()> files;
    for (std::size_t index = 0; index < files.size(); ++index) {
        files[index] = directory / (std::string(kLanguages[index].locale_) + ".xml");
    }
    std::string error;
    if (!UI::LocalizationManager::GetInstance().LoadFiles(files, locale, "en", error)) {
        std::cerr << error << '\n';
        return false;
    }
    return true;
}

/**
 * @brief Expand translatable captions while preserving raw numeric measurements.
 * @param key Resource key or literal.
 * @return Owned caption, retaining a missing ID for diagnostics.
 */
std::string Translate(std::string_view key) {
    if (!key.starts_with('@')) {
        return std::string(key);
    }

    /*
     * A leading @ would send a missing key back through the layout resource parser
     * and reject the entire window. Keep a readable literal for incomplete catalogs.
     */
    const auto id    = key.substr(1);
    const auto value = UI::LocalizationManager::GetInstance().Format(id);
    return value ? *value : std::string(id);
}

/**
 * @brief Tint a local copy so the same path can serve several control states.
 * @param name Base SVG filename.
 * @param color Desired foreground.
 * @return XML accepted by SvgView.
 */
std::string LoadIconSource(std::string_view name, SkColor color) {
    /*
     * File bytes never change while the window is open. Only the temporary copy is tinted.
     */
    static std::unordered_map<std::string, std::string> sources;
    auto [entry, inserted] = sources.try_emplace(std::string(name));
    if (inserted) {
        const auto bytes = ReadAsset("icons", entry->first + ".svg");
        entry->second.assign(bytes.begin(), bytes.end());
    }

    /*
     * Preserve explicit colors on multi-ink glyphs such as the orientation widget.
     */
    constexpr std::string_view kToken = "currentColor";
    auto                       source = entry->second;
    const auto                 ink    = Common::Format("#{:06x}", color & 0xffffff);
    for (auto pos = source.find(kToken); pos != std::string::npos;
         pos      = source.find(kToken, pos + ink.size())) {
        source.replace(pos, kToken.size(), ink);
    }
    return source;
}

/**
 * @brief Retain the small fixed set of scene textures for the process lifetime.
 * @param directory Packaged image directory.
 * @param name Layer stem without extension.
 * @return Shared immutable texture or null when decoding failed.
 */
static sk_sp<SkImage> LoadImage(std::string_view directory, std::string_view name) {
    /*
     * Paired views share pixels but maintain independent clipping and scaling.
     */
    static thread_local std::unordered_map<std::string, sk_sp<SkImage>> layers;
    auto [entry, inserted] = layers.try_emplace(std::string(directory) + "/" + std::string(name));
    if (inserted) {
        const auto bytes = ReadAsset(directory, std::string(name) + ".png");
        if (!bytes.empty()) {
            entry->second =
                SkImages::DeferredFromEncodedData(SkData::MakeWithCopy(bytes.data(), bytes.size()));
        }
        if (!entry->second) {
            std::cerr << "Invalid image asset " << name << '\n';
        }
    }
    return entry->second;
}

sk_sp<SkImage> LoadLayer(std::string_view name) {
    return LoadImage("scene", name);
}

sk_sp<SkImage> LoadMatcap(int index) {
    return index >= 0 && index < int(kMatcaps.size()) ? LoadImage("matcap", kMatcaps[index])
                                                      : nullptr;
}

}
