/**
 * @file catalog.h
 * @brief Owns stable font records and their lookup keys.
 */

#ifndef XOS_SYSTEM_FONTS_CATALOG_H
#define XOS_SYSTEM_FONTS_CATALOG_H

#include "name.h"
#include "system-fonts.h"

#include <unordered_map>
#include <vector>

namespace XOS::SystemFonts::Detail {

/**
 * @brief Records the winning face for a spelling during catalog construction.
 */
struct Match {
    /**
     * @brief Stable position even if the growing face vector moves.
     */
    std::size_t position_;

    /**
     * @brief Higher scores take precedence when aliases collide.
     */
    int priority_;
};

/**
 * @brief Owns one index built privately before publication to concurrent readers.
 */
class Catalog {
public:

    /**
     * @brief Builds a complete index using the selected platform's local files.
     * @throws std::bad_alloc If metadata cannot be retained.
     */
    Catalog();

    /**
     * @brief Borrows a face without copying paths or allocating a lookup key.
     * @param name UTF-8 query valid for this call.
     * @return Stable face pointer or nullptr if absent.
     */
    [[nodiscard]] const Font* Lookup(std::string_view name) const noexcept {
        /*
         * The table is immutable after construction, including on misses.
         */
        const auto found = names_.find(name);
        return found == names_.end() ? nullptr : &fonts_[found->second.position_];
    }

    /**
     * @brief Borrows all published records.
     * @return Contiguous view valid for the catalog lifetime.
     */
    [[nodiscard]] std::span<const Font> GetFaces() const noexcept {
        return fonts_;
    }

private:

    /**
     * @brief Installs an alias for the next face and resolves conflicts deterministically.
     * @param name Nonempty candidate spelling copied only for a new key.
     * @param priority Match category and style preference.
     * @throws std::bad_alloc If the index cannot grow.
     */
    void Add(const std::string& name, int priority) {
        /*
         * Equal scores preserve the first path and face index in discovery order.
         */
        const Match match{fonts_.size(), priority};
        const auto [entry, inserted] = names_.try_emplace(name, match);
        if (!inserted && priority > entry->second.priority_) {
            entry->second = match;
        }
    }

    /**
     * @brief Owns face data for all borrowed pointers and views.
     */
    std::vector<Font> fonts_;

    /**
     * @brief Owns distinct localized spellings and their selected positions.
     */
    std::unordered_map<std::string, Match, Name, Name> names_;
};

}

#endif
