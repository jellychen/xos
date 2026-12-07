/**
 * @file element-state.h
 * @brief Defines the interaction state shared by all elements.
 */

#ifndef NXR_UI_VIEW_BASE_ELEMENT_STATE_H
#define NXR_UI_VIEW_BASE_ELEMENT_STATE_H

namespace XOS::UI {

/**
 * @brief Visual state in increasing order of precedence.
 */
enum class ElementState {
    NORMAL,
    HOVER,
    FOCUS,
    DISABLED
};

}

#endif
