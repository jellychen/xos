/**
 * @file inspection-focus.h
 * @brief Move the dashboard to one verified feature without sharing the scene.
 */
#ifndef APP_SR3D_EVENT_INSPECTION_FOCUS_H
#define APP_SR3D_EVENT_INSPECTION_FOCUS_H

#include "../model/inspection-site.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Window-local value event. A negative row releases the temporary inspection view.
 */
struct InspectionFocus {
    /**
     * @brief Topology, open boundaries or intersections in inspector order.
     */
    int row_ = -1;

    /**
     * @brief The only source coordinates required to draw the current guide.
     */
    InspectionSite site_;

    /**
     * @brief Fly back on user dismissal. Restore immediately before replacing a mesh.
     */
    bool animate_return_ = false;
};

}
#endif
