/**
 * @file v.cc
 * @brief Use native endonyms for the language selector.
 */

#include "v.h"
#include "../menu-item/v.h"
#include "../../res/languages.h"
#include "../button/v.h"
#include "components/ui/intl/localization-manager.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Use native endonyms for the language selector.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node LanguageMenu(const State& state, const Dispatch& send) {
    const auto locale = UI::LocalizationManager::GetInstance().GetLocale();
    auto       list   = Build::Column().Gap(2);
    for (std::size_t index = 0; index < kLanguages.size(); ++index) {
        const auto& language = kLanguages[index];
        list.Children(MenuItem(
            language.name_,
            language.flag_,
            Bind(send, Command::LANGUAGE, static_cast<int>(index)),
            locale == language.locale_,
            18));
    }
    return list;
}

}
