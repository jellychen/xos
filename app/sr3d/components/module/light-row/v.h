/**
 * @file v.h
 * @brief Select or hide one light without touching mesh indices.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_LIGHT_ROW_V_H
#define APP_SR3D_COMPONENTS_MODULE_LIGHT_ROW_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Select or hide one light without touching mesh indices.
 * @param state Window snapshot.
 * @param index Document light index.
 * @param last Whether this ends the tree.
 * @param send Window event publisher.
 * @return Detached control declaration.
 */
[[nodiscard]] Node LightRow(const State& state, int index, bool last, const Dispatch& send);

}
#endif
