/**
 * @file rig-editor.h
 * @brief Per-document draft. Only the serial rig worker touches Turbo Shape.
 */
#ifndef APP_SR3D_MODEL_RIG_EDITOR_H
#define APP_SR3D_MODEL_RIG_EDITOR_H
#include "mesh-version.h"
#include "rig-view.h"
#include <glm/mat4x4.hpp>

namespace XOS::Sr3d::Detail {
struct RigPart {
    int                                index_ = -1;
    std::shared_ptr<const Cage>        cage_;
    glm::mat4                          world_{1};
    bool                               smooth_ = true;
    std::shared_ptr<const std::string> saved_;
};

class RigEditor final {
public:

    RigEditor(
        std::shared_ptr<const Cage>        cage,
        bool                               smooth,
        std::shared_ptr<const std::string> saved = {});
    explicit RigEditor(std::vector<RigPart> parts);
    ~RigEditor();
    /** @brief Sample the authored clip for the scene transport, without touching document state. */
    [[nodiscard]] std::shared_ptr<const Nerion::Geometry> Sample(double seconds);
    /** @brief Apply a burst of tablet samples, then rebuild the heat map only once. */
    [[nodiscard]] std::shared_ptr<const RigView> Paint(std::span<const RigRequest> samples);
    /** @brief Run one transaction and return an immutable, renderable snapshot. */
    [[nodiscard]] std::shared_ptr<const RigView> Run(const RigRequest& request);

private:

    struct Draft;
    std::unique_ptr<Draft> draft_;
};
}
#endif
