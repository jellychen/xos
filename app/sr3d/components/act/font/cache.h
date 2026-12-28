/**
 * @file cache.h
 * @brief Per-window least recently used cache of prepared physical fonts.
 */
#ifndef APP_SR3D_COMPONENTS_ACT_FONT_CACHE_H
#define APP_SR3D_COMPONENTS_ACT_FONT_CACHE_H

#include "sample.h"
#include <algorithm>
#include <list>
#include <unordered_map>

namespace XOS::Sr3d::Detail {

/** @brief UI-thread cache keyed by stable addresses in SystemFonts::List(). */
class FontCache {
public:

    FontCache()                            = default;
    FontCache(const FontCache&)            = delete;
    FontCache& operator=(const FontCache&) = delete;

    static constexpr std::size_t kCapacity = 64;

    /** @brief Null means not yet loaded. Failed decodes have an empty cached sample. */
    const FontSample* Find(Face key) {
        const auto it = lookup_.find(key);
        if (it == lookup_.end()) {
            return nullptr;
        }
        entries_.splice(entries_.begin(), entries_, it->second);
        return &it->second->second;
    }

    /** @brief Keep active rows resident while dropping the oldest other entry. */
    void Store(Face key, FontSample value, std::span<const Face> pinned) {
        if (Find(key)) {
            return;
        }
        if (entries_.size() == kCapacity) {
            auto it = entries_.end();
            do {
                if (it == entries_.begin()) {
                    return;
                }
                --it;
            } while (std::find(pinned.begin(), pinned.end(), it->first) != pinned.end());
            lookup_.erase(it->first);
            entries_.erase(it);
        }
        entries_.emplace_front(key, std::move(value));
        lookup_.emplace(key, entries_.begin());
    }

    [[nodiscard]] std::size_t Size() const {
        return entries_.size();
    }

private:

    using Entries = std::list<std::pair<Face, FontSample>>;
    Entries                                     entries_;
    std::unordered_map<Face, Entries::iterator> lookup_;
};

}

#endif
