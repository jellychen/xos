/**
 * @file primitive.h
 * @brief Exchange live generator changes without exposing renderer objects.
 */

#ifndef APP_SR3D_EVENT_PRIMITIVE_H
#define APP_SR3D_EVENT_PRIMITIVE_H

#include "transform.h"
#include "app/sr3d/model/loader.h"

#include "primitive-highlight.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief One gesture on a numeric generator field of a specific object.
 */
struct PrimitiveEdit {
    int                     object_;
    int                     field_;
    TransformChanged::Phase phase_;
    float                   value_;
};

/**
 * @brief Share one generated result with the inspector and the dashboard.
 */
struct PrimitiveRebuilt {
    int         object_;
    Primitive   parameters_;
    ModelImport mesh_;
};

}

#endif
