/**
 * @file v.h
 * @brief Offer model and image output independently.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_DOCUMENT_MENU_V_H
#define APP_SR3D_COMPONENTS_MODULE_DOCUMENT_MENU_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Offer model and image output independently.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node DocumentMenu(const State& state, const Dispatch& send);

}

#endif
