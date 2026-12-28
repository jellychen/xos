/**
 * @file geometry-ready.h
 * @brief Return a checked result to the originating controller only.
 */
#ifndef APP_SR3D_EVENT_GEOMETRY_READY_H
#define APP_SR3D_EVENT_GEOMETRY_READY_H
#include "app/sr3d/model/simulation.h"
#include "app/sr3d/model/inspection.h"
#include "app/sr3d/model/reconstruction.h"
#include "command.h"
#include "app/sr3d/model/project-part.h"

namespace XOS::Sr3d::Detail {
/** @brief Immutable worker completion. Tickets isolate cancellation and document changes. */
struct GeometryReady {
    uint64_t                          ticket_  = 0;
    Command                           command_ = Command::INSPECT;
    int                               object_  = 0;
    std::shared_ptr<const Inspection> inspection_;
    Reconstruction                    reconstruction_;
    std::filesystem::path             path_;
    std::shared_ptr<const Project>    project_;
    bool                              ok_ = false;
    Simulation simulation_;
    Lighting lighting_;
    SceneOutline tree_;
    /**
     * @brief Validated project optics returned with the document rows.
     */
    ProjectCamera camera_;
};
}
#endif
