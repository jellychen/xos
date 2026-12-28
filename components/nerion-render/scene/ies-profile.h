/**
 * @file ies-profile.h
 * @brief Immutable photometric distribution for IES texture nodes.
 */

#ifndef NXR_RENDER_SCENE_IES_PROFILE_H
#define NXR_RENDER_SCENE_IES_PROFILE_H

#include <glm/vec3.hpp>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace XOS::Nerion {

class Texture;

namespace Detail {
class ViewCompiler;
}

/**
 * @brief Share a measured LM-63 intensity table across materials and scenes.
 * @details Directions use the profile's photometric frame. The polar axis points down
 * negative Z and the zero azimuth lies along negative Y. The result includes the
 * candela and ballast multipliers and the D65 conversion to radiometric strength.
 */
class IesProfile final {
public:

    /**
     * @brief Read a local photometric distribution. No external tilt file is opened.
     * @param path Path to a text LM-63 file.
     * @return Immutable profile independent of the source file.
     * @throws std::runtime_error If reading the file fails.
     * @throws std::invalid_argument For malformed or incomplete data.
     */
    [[nodiscard]] static std::shared_ptr<const IesProfile> Load(const std::filesystem::path& path);

    /**
     * @brief Decode an in-memory LM-63 distribution using type A, B or C angles.
     * @param text Complete photometric file contents, retained for export.
     * @return Immutable angular distribution.
     * @throws std::invalid_argument For invalid scales, angles, dimensions or samples.
     */
    [[nodiscard]] static std::shared_ptr<const IesProfile> Parse(std::string text);

    /**
     * @brief Evaluate the profile at an arbitrary non-unit direction without allocating.
     * @param direction Direction in the local photometric frame.
     * @return Radiometric strength or zero outside the measured domain.
     */
    [[nodiscard]] float Sample(glm::vec3 direction) const noexcept;

    /**
     * @brief Access the original unmodified photometry for serialization.
     * @return LM-63 text owned by the profile.
     */
    [[nodiscard]] const std::string& Source() const noexcept {
        return source_;
    }

private:

    friend class Detail::ViewCompiler;

    /**
     * @brief Retain the immutable angular lookup only when a live mesh direction needs it.
     * @details Copies of the same distribution share the allocation across graph publications.
     */
    struct AngularTable {
        /**
         * @brief Serialize the first compilation across threads and both renderer variants.
         */
        std::once_flag ready_;

        /**
         * @brief Nearest-filtered polynomial coefficients and nonuniform interval bounds.
         */
        std::shared_ptr<const Texture> image_;

        /**
         * @brief Power-of-two multiplier restoring the original radiometric units.
         */
        float scale_ = 1.f;
    };

    /**
     * @brief Shared lazy state independent of all graph inputs and device objects.
     */
    std::shared_ptr<AngularTable> table_ = std::make_shared<AngularTable>();

    /**
     * @brief Extend one axis by the same two boundary taps used by direct sampling.
     * @param polar Select vertical angles instead of the azimuth.
     * @return Additive intensity offsets with one extra sample at each end.
     */
    [[nodiscard]] std::vector<std::size_t> PaddedOffsets(bool polar) const;

    /**
     * @brief Create an unpublished profile during validated decoding.
     */
    IesProfile() = default;

    /**
     * @brief Original text including source metadata and tilt information.
     */
    std::string source_;

    /**
     * @brief Sorted radians and offsets into the original horizontal-major sample grid.
     * @details Reflected sectors reuse original samples. The offsets from the two
     * axes add to one linear index even after a type B axis swap.
     */
    std::vector<std::pair<float, std::size_t>> azimuth_, polar_;

    /**
     * @brief Linear radiometric intensity at each measured direction.
     */
    std::vector<float> intensity_;
};

}  // namespace XOS::Nerion
#endif
