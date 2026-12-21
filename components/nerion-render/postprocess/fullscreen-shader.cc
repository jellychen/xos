/**
 * @file fullscreen-shader.cc
 * @brief Check custom shader storage before reaching native program creation.
 */

#include "fullscreen-shader.h"

#include <stdexcept>

namespace XOS::Nerion {
namespace {

/**
 * @brief Check source text and SPIR-V instruction framing before handing them to a driver.
 * @param sources Backend variants of one stage.
 * @throws std::invalid_argument If text is truncated or SPIR-V has invalid word counts.
 */
void ValidateStorage(const ShaderSources& sources) {
    if (sources.gles_.find('\0') != std::string::npos ||
        sources.metal_.find('\0') != std::string::npos ||
        sources.d3d12_.find('\0') != std::string::npos) {
        throw std::invalid_argument("NXR shader source contains a NUL");
    }
    const auto& words = sources.vulkan_;
    if (words.empty()) {
        return;
    }
    if (words.size() < 6 || words.front() != 0x07230203u || words[3] == 0 || words[4] != 0) {
        throw std::invalid_argument(
            "NXR Vulkan shader requires a valid native-endian SPIR-V header");
    }
    // Walk only instruction framing here. The SDK compiler/validator verifies their semantics.
    for (std::size_t offset = 5; offset < words.size();) {
        const auto length = words[offset] >> 16;
        if (length == 0 || length > words.size() - offset) {
            throw std::invalid_argument("NXR Vulkan shader has a truncated SPIR-V instruction");
        }
        offset += length;
    }
}

}  // namespace

/**
 * @brief Validate and retain both stage bundles.
 * @param fragment Required fragment code in at least one supported form.
 * @param vertex Optional backend-specific fullscreen vertex code.
 */
FullscreenShader::FullscreenShader(const ShaderSources& fragment, const ShaderSources& vertex)
    : fragment_(fragment), vertex_(vertex) {
    if (fragment_.gles_.empty() && fragment_.metal_.empty() && fragment_.vulkan_.empty() &&
        fragment_.d3d12_.empty()) {
        throw std::invalid_argument("NXR fullscreen shader needs a fragment stage");
    }
    ValidateStorage(fragment_);
    ValidateStorage(vertex_);
}

}  // namespace XOS::Nerion
