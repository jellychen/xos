/**
 * @file v.h
 * @brief Single-selection 3D type inspector.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_TEXT_PROPERTIES_V_H
#define APP_SR3D_COMPONENTS_MODULE_TEXT_PROPERTIES_V_H
#include "../base/base.h"
#include "app/sr3d/model/text-spec.h"

namespace XOS::Sr3d::Detail {
Node TextPanel(const TextSpec& text, const Dispatch& send, bool locked);
void BindTextPanel(UI::ElementGroup& root, const Dispatch& send);
bool ReadTextPanel(UI::ElementGroup& root, TextSpec& draft);
void ShowTextProfile(UI::ElementGroup& root, const TextSpec& draft);
}
#endif
