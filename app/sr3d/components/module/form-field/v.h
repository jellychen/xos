/**
 * @file v.h
 * @brief Provide a dark editable text field with an explicit accessible name.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_FORM_FIELD_V_H
#define APP_SR3D_COMPONENTS_MODULE_FORM_FIELD_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Provide a dark editable text field with an explicit accessible name.
 * @param id Stable identifier for lookup.
 * @param label Accessible caption key.
 * @param text Current input text.
 * @param submit Optional dialog action for an explicit Return outside IME composition.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node FormField(Key id, Key label, Key text, const Click& submit = {});

}

#endif
