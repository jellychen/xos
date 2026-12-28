/**
 * @file v.h
 * @brief Present a setting's dependent fields below its permanent control.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_INSPECTOR_REVEAL_V_H
#define APP_SR3D_COMPONENTS_MODULE_INSPECTOR_REVEAL_V_H

#include "../base/base.h"
#include <optional>

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep a zero-height anchor when the switch has no dependent content.
 * @param key Stable name within this inspector, independent of language and row order.
 * @param body Natural-height fields including their own leading and trailing spacing.
 * @return A clipped, nonshrinking column. A closed column owns no controls.
 */
[[nodiscard]] Node RevealBody(Key key, std::optional<Node> body);

/**
 * @brief Continue matched disclosures from their last displayed heights.
 * @param previous Outgoing property list with its last layout still available.
 * @param current Newly mounted list, before the first layout or paint.
 * @param scale Host pixel ratio used when recording retiring controls.
 */
void TransitionBodies(
    const UI::ElementGroup& previous,
    UI::ElementGroup&       current,
    SkSize                  scale = SkSize::Make(1, 1));

}

#endif
