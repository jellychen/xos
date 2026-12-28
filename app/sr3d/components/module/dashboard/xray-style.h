/**
 * @file xray-style.h
 * @brief Temporary inspection shading and transparency for through-selection in a single dashboard.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_XRAY_STYLE_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_XRAY_STYLE_H

#include "components/nerion/scene/geometry.h"
#include "components/nerion/scene/mesh.h"
#include "components/nerion/scene/material/inspect.h"
#include <tuple>
#include <vector>

namespace XOS::Sr3d::Detail {

/** @brief Own the temporary viewport bindings without touching shared source materials. */
class XrayStyle final {
public:
    XrayStyle(const std::shared_ptr<Nerion::Object3D>& root, bool inspect, bool through)
        : inspect_(inspect), through_(through) {
        try {
            Apply(root);
        } catch (...) {
            Restore();
            throw;
        }
    }

    XrayStyle(const XrayStyle&)            = delete;
    XrayStyle& operator=(const XrayStyle&) = delete;

    ~XrayStyle() { Restore(); }

    [[nodiscard]] bool Matches(bool inspect, bool through) const noexcept {
        return inspect_ == inspect && through_ == through;
    }

private:
    void Restore() noexcept {
        for (auto& [node, shared, groups] : originals_) {
            if (const auto mesh = node.lock()) {
                mesh->SwapMaterialBindings(shared, groups);
            }
        }
    }

    void Apply(const std::shared_ptr<Nerion::Object3D>& node) {
        if (const auto mesh = std::dynamic_pointer_cast<Nerion::Mesh>(node)) {
            auto display = inspect_ ? Nerion::MeshMaterial(Nerion::MeshInspectMaterial{})
                                    : mesh->GetMaterial();
            std::vector<Nerion::MeshMaterial> slots;
            if (through_) {
                const auto& geometry = mesh->GetGeometry();
                const auto dense = geometry && (geometry->Indices().empty()
                    ? geometry->Vertices().size() : geometry->Indices().size()) >= 3'000'000;
                const auto fade = [dense](Nerion::MeshMaterial& material) {
                    if (dense && !material.Transparent()) material.force_single_pass_ = true;
                    material.opacity_ *= .32f;
                    material.transparent_ = true;
                    material.depth_write_override_ = true;
                    material.MarkNeedsUpdate();
                };
                fade(display);
                if (!inspect_) {
                    slots = mesh->materials_;
                    for (auto& slot : slots) fade(slot);
                }
            }
            auto& saved = originals_.emplace_back(
                mesh, std::make_shared<Nerion::MeshMaterial>(std::move(display)), std::move(slots));
            mesh->SwapMaterialBindings(std::get<1>(saved), std::get<2>(saved));
        }
        for (const auto& child : node->Children()) {
            Apply(child);
        }
    }

    bool inspect_;
    bool through_;
    std::vector<std::tuple<std::weak_ptr<Nerion::Mesh>, std::shared_ptr<Nerion::MeshMaterial>,
                           std::vector<Nerion::MeshMaterial>>> originals_;
};
}
#endif
