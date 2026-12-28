/**
 * @file language.h
 * @brief A successfully applied localization change.
 */
#ifndef APP_SR3D_HISTORICAL_ITEMS_LANGUAGE_H
#define APP_SR3D_HISTORICAL_ITEMS_LANGUAGE_H

#include <string>

namespace XOS::Sr3d::Detail {

/** @brief A successfully applied localization change. */
struct LanguageItem {
    std::string before_;
    std::string after_;
};

}
#endif
