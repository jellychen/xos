/**
 * @file finish-material.h
 * @brief Map a document recipe to the same physical material in all three render modes.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_FINISH_MATERIAL_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_FINISH_MATERIAL_H
#include "app/sr3d/model/finish.h"
#include "components/nerion/scene/material/standard.h"

namespace XOS::Sr3d::Detail {

/** @brief Per-object map cache. UV edits retain the original decoded texels. */
class FinishMaterial final {
public:

    /**
     * @brief Build a physical surface with all enabled channels.
     * @param finish Document recipe.
     * @return Standard material shared by raster and tracing backends.
     */
    [[nodiscard]] Nerion::MeshStandardMaterial Build(const Finish& finish);

private:

    struct Binding {
        FinishMap                              first_, second_;
        std::shared_ptr<const Nerion::Texture> pixels_;
    };

    std::array<Binding, int(Channel::COUNT)>             textures_{};
    FinishKind                                           kind_ = FinishKind::COUNT;
    [[nodiscard]] std::shared_ptr<const Nerion::Texture> Texture(const Finish& finish, Channel key);
};
}
#endif
