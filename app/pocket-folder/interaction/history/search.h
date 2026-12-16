/**
 * @file search.h
 * @brief Match version notes and changed paths without allocating lowercase copies.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_HISTORY_SEARCH_H
#define APP_POCKET_FOLDER_INTERACTION_HISTORY_SEARCH_H

#include <algorithm>
#include <string_view>

namespace XOS::PocketFolder {

/**
 * @brief Compare ASCII letters without allocating lowercase copies of version notes.
 * @param text Candidate UTF-8 text.
 * @param query Nonempty query.
 * @return True for a substring match.
 */
inline bool Contains(std::string_view text, std::string_view query) {
    auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? int(c) + 32 : int(c); };
    return std::search(
               text.begin(), text.end(), query.begin(), query.end(), [lower](char a, char b) {
                   return lower(a) == lower(b);
               }) != text.end();
}

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_HISTORY_SEARCH_H
