/**
 * @file panorama.h
 * @brief Share a bounded scene-linear panorama and its filtered lighting between snapshots.
 */
#ifndef APP_SR3D_MODEL_PANORAMA_H
#define APP_SR3D_MODEL_PANORAMA_H

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace XOS::Nerion {
class Environment;
}

namespace XOS::Sr3d::Detail {

/**
 * @brief Document-owned illumination, independent of the import path or GPU backend.
 */
struct Panorama {
    /**
     * @brief Maximum filtered source resolution, matching the compact cube atlas.
     */
    static constexpr int max_width_  = 1024;
    static constexpr int max_height_ = 512;

    /**
     * @brief Display basename, dimensions in pixels and interleaved RGB half-floats.
     */
    std::string name_;
    int         source_width_  = 0;
    int         source_height_ = 0;
    bool        hdr_           = true;

    /**
     * @brief Mark packaged sources independently of potentially identical local names.
     */
    bool builtin_ = false;

    /**
     * @brief Dimensions of the filtered document copy.
     */
    int                        width_  = 0;
    int                        height_ = 0;
    std::vector<std::uint16_t> rgb_;

    /**
     * @brief Small tone-mapped RGBA preview, generated alongside the lighting data.
     */
    static constexpr int      preview_width_  = 640;
    static constexpr int      preview_height_ = 320;
    std::vector<std::uint8_t> preview_;

    /**
     * @brief Device-independent prefilter, built once on the asset worker.
     */
    std::shared_ptr<const Nerion::Environment> map_;

    /**
     * @brief Verify and bake a freshly decoded or restored panorama before publication.
     * @throws std::invalid_argument If the source has invalid dimensions or radiance.
     */
    void Bake();

    /**
     * @brief Load a local HDR, JPEG or PNG panorama without retaining its source path.
     * @param path User-selected local image.
     * @param builtin True only for a trusted catalog entry.
     * @return Immutable pixels and radiance for all subsequent viewport frames.
     * @throws std::exception If the image is malformed, too large or unreadable.
     */
    [[nodiscard]] static std::shared_ptr<const Panorama> Load(
        const std::filesystem::path& path,
        bool                         builtin = false);
};

}
#endif
