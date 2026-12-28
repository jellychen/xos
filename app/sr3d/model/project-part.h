/**
 * @file project-part.h
 * @brief Share one immutable object between persistence, inspection and export workers.
 */
#ifndef APP_SR3D_MODEL_PROJECT_PART_H
#define APP_SR3D_MODEL_PROJECT_PART_H
#include "app/sr3d/model/simulation.h"
#include "mesh-version.h"
#include "project-camera.h"
#include "lighting.h"
#include "scene-outline.h"
#include "finish.h"
#include "app/sr3d/model/motion.h"
#include "app/sr3d/model/surface-shading.h"
#include "app/sr3d/historical/items/transform.h"
#include <glm/mat4x4.hpp>
#include <optional>

namespace XOS::Sr3d::Detail {
/** @brief A captured document row in local coordinates, including the exact world frame. */
struct ProjectPart {
    std::shared_ptr<const Cage>        cage_;
    std::shared_ptr<const MeshVersion> version_;
    glm::mat4                          world_{1.f};
    SavedTransform                     pose_{};
    std::optional<Primitive>           generator_;
    std::string                        name_;
    int                                kind_     = -1;
    bool                               hidden_   = false;
    bool                               locked_   = false;
    bool                               selected_ = false;
    bool                               active_   = false;
    FinishBook finishes_;
    /** @brief A non-printing guide, retained without copying its pixel storage. */
    std::shared_ptr<const Nerion::Texture> reference_;
    /** @brief Percentage applied to the guide, independent of its source alpha. */
    int reference_opacity_ = 100;
    Motion motion_;
    /** @brief Authored shading does not participate in topology, repair or mesh export. */
    SurfaceShading shading_;
};

using Project = std::vector<ProjectPart>;
/**
 * @brief Serialize the editable document and replace only after a complete write.
 * @param project Immutable object rows.
 * @param path Destination project file.
 * @param lighting Document lights.
 * @param tree Scene tree, or null for a flat hierarchy.
 * @param simulation World settings.
 * @param camera Stored lens and projection. Defaults retain legacy compatibility.
 * @return True after a complete project replaces its destination.
 */
[[nodiscard]] bool SaveProject(
    const Project&               project,
    const std::filesystem::path& path,
    const Lighting&              lighting = {},
    const SceneOutline*          tree     = nullptr,
    const Simulation&            simulation = {},
    ProjectCamera                camera     = {});
/**
 * @brief Validate all project data before updating any optional output.
 * @param path Input project file.
 * @param lighting Optional destination for lights.
 * @param tree Optional destination for the hierarchy.
 * @param simulation Optional destination for world settings.
 * @param camera Optional destination for the lens and projection, defaulted for legacy files.
 * @return Loaded rows, including an empty scene, or nullopt for invalid input.
 */
[[nodiscard]] std::optional<Project> LoadProject(
    const std::filesystem::path& path,
    Lighting*                    lighting = nullptr,
    SceneOutline*                tree     = nullptr,
    Simulation*                  simulation = nullptr,
    ProjectCamera*               camera     = nullptr);
/** @brief Only the exported copy may be repositioned. */
enum class ExportPosition {
    WORLD,
    BED_CENTER
};

/**
 * @brief Write evaluated world geometry without mutating the project.
 * @param project Frozen document rows.
 * @param selected Limit output to the visible selection.
 * @param path Destination mesh file.
 * @param position Preserve world coordinates or center the exported assembly on Z=0.
 * @return True after a complete file replaces the destination.
 */
[[nodiscard]] bool ExportMesh(
    const Project&               project,
    bool                         selected,
    const std::filesystem::path& path,
    ExportPosition               position = ExportPosition::WORLD);
}
#endif
