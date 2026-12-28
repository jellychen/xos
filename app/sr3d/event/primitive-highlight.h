/**
 * @file primitive-highlight.h
 * @brief Identify the hovered or edited measurement for a single window.
 */
#ifndef APP_SR3D_EVENT_PRIMITIVE_HIGHLIGHT_H
#define APP_SR3D_EVENT_PRIMITIVE_HIGHLIGHT_H

namespace XOS::Sr3d::Detail {

/**
 * @brief Identify the hovered or edited measurement for a single window.
 */
struct PrimitiveHighlight {
    int  object_;
    int  field_;
    bool editing_;
    bool active_;
};

}
#endif
