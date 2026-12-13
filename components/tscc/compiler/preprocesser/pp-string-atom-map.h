/**
 * @file pp-string-atom-map.h
 * @brief Interns preprocessing spellings into stable integer atom identifiers.
 */

#ifndef TSCC_PP_STRING_ATOM_MAP_H
#define TSCC_PP_STRING_ATOM_MAP_H

#include "pp-common-types.h"

#include <string_view>

namespace XOS::TSCC::PP {

/**
 * @brief Interns preprocessing spellings into stable integer atom identifiers.
 */
class TStringAtomMap {
public:

    /**
     * @brief Registers directive and built-in spellings in the initial atom table.
     */
    TStringAtomMap();

    /**
     * @brief Returns an interned atom identifier, adding no new mapping.
     *
     * @param s Spelling borrowed during lookup.
     * @return Existing atom identifier, or zero if the spelling has not been interned.
     */
    int GetAtom(std::string_view s) const {
        const auto it = atom_map_.find(s);
        return it == atom_map_.end() ? 0 : it->second;
    }

    /**
     * @brief Returns an existing atom or interns a new string and assigns an identifier.
     *
     * @param s Spelling borrowed during lookup and copied into pool storage when new.
     * @return Stable integer identifier for the supplied spelling in this atom table.
     */
    int GetAddAtom(std::string_view s);

    /**
     * @brief Returns the stored spelling for an atom identifier.
     *
     * @param atom Interned token or spelling identifier in the current atom table.
     * @return Borrowed spelling pointer. Unassigned entries inside string_map_ return the bad-token
     * spelling; atom must be a valid nonnegative index below string_map_.size().
     */
    const char* GetString(int atom) const {
        return string_map_[atom]->data();
    }

    /**
     * @brief Returns the size and bytes already stored for an interned atom.
     * @param atom Valid atom index in the spelling table.
     * @return Borrowed spelling, including the fallback for unassigned entries.
     */
    std::string_view GetSpelling(int atom) const {
        return *string_map_[atom];
    }

protected:

    /**
     * @brief Disables copying of this object by retaining an inaccessible copy declaration.
     *
     * @param other Existing object referenced by the copy or assignment operation.
     */
    TStringAtomMap(TStringAtomMap& other);

    /**
     * @brief Disables assignment through an inaccessible declaration with no implementation.
     *
     * @param other Existing object referenced by the copy or assignment operation.
     * @return Reference to the assigned object; this inaccessible declaration has no definition.
     */
    TStringAtomMap& operator=(TStringAtomMap& other);

    /**
     * @brief Stable literal or pooled spelling views mapped to interned integer atoms.
     */
    TUnorderedMap<std::string_view, int, TStringHash> atom_map_;

    /**
     * @brief Mapping from atom identifiers to stable pointers in atom_map_.
     */
    TVector<const std::string_view*> string_map_;

    /**
     * @brief Next atom identifier available for a newly interned spelling.
     */
    int next_atom_;

    /**
     * @brief Registers a string with a predetermined atom identifier.
     *
     * @param s Stable NUL-terminated spelling in static storage or the map's pool.
     * @param atom Interned token or spelling identifier in the current atom table.
     */
    void AddAtomFixed(std::string_view s, int atom);
};

}  // namespace XOS::TSCC::PP

#endif
