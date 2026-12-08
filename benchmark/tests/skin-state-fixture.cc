/**
 * @file skin-state-fixture.cc
 * @brief Observe native skinning inputs and pose matrices before GPU submission.
 */

#include "skin-state-fixture.h"

#include "../../components/nerion/adapter/morph-deltas.h"
#include "../../components/nerion/scene/lod-history.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/skin.h"
#include "../../components/nerion/scene/transforms.h"

#include <algorithm>
#include <bit>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <stdexcept>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Identify the packed color-only record used by the backend vertex shaders.
 */
constexpr std::uint32_t colorRecord = 0xfffffffeu;

/**
 * @brief Append a 4x4 matrix in the same column order used by the shader.
 * @param file Destination of the tab-delimited record.
 * @param matrix Transform to append after the record tag.
 */
void WriteMatrix(std::ostream& file, const Detail::Matrix& matrix) {
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            file << '\t' << matrix[column][row];
        }
    }
}

/**
 * @brief Record one skin's palette order and the bind and animated transforms for each joint.
 * @param file Destination of the tab-delimited records.
 * @param skin Source joint bindings retained by the scene.
 * @param draw Camera draw packet containing the evaluated joint palette.
 */
void WriteJoints(std::ostream& file, const Skin& skin, const Detail::Draw& draw) {
    const auto palette = draw.Palette();
    if (palette.size() != skin.joints_.size()) {
        throw std::runtime_error("Skin state found a different joint count in the draw packet");
    }
    for (std::size_t i = 0; i < palette.size(); ++i) {
        const auto joint = skin.joints_[i].lock();
        auto       index = skin.joints_.size();
        // Some rigs place ordinary transform nodes between two joints.
        for (auto* parent = joint->Parent(); parent; parent = parent->Parent()) {
            const auto found = std::ranges::find_if(
                skin.joints_, [parent](const auto& candidate) { return candidate.lock().get() == parent; });
            if (found != skin.joints_.end()) {
                index = static_cast<std::size_t>(found - skin.joints_.begin());
                break;
            }
        }
        if (joint->name_.find_first_of("\t\r\n") != std::string::npos) {
            throw std::runtime_error("A test joint name contains a record delimiter");
        }
        file << "joint\t" << joint->name_ << '\t' << index;
        for (const float component : skin.inverse_bind_[i]) {
            file << '\t' << component;
        }
        WriteMatrix(file, draw.model_ * palette[i]);
        file << '\n';
    }
}

/**
 * @brief Record base geometry and evaluate all vertices from the actual draw packet.
 * @param file Destination of the tab-delimited records.
 * @param draw Camera draw packet supplying the geometry and current pose.
 */
void WriteVertices(std::ostream& file, const Detail::Draw& draw) {
    const auto& geometry = *draw.geometry_;
    const auto  vertices = geometry.Vertices();
    const auto  skin     = geometry.SkinVertices();
    const auto& pose     = *draw.pose_;
    const auto  palette  = draw.Palette();

    // Read the same packed displacement offsets and weights as the vertex shader.
    std::vector<glm::vec4> deltas;
    if (!pose.morph_.empty()) {
        deltas.resize(Detail::MorphTexelCount(geometry));
        Detail::PackMorphDeltas(geometry, deltas);
    }
    file << "indices";
    for (const auto element : geometry.Indices()) {
        file << '\t' << element;
    }
    file << '\n';
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        const auto& point = vertices[i].position_;
        file << "vertex\t" << point.x_ << '\t' << point.y_ << '\t' << point.z_;
        for (const float joint : skin[i].joints_) {
            file << '\t' << joint;
        }
        for (const float weight : skin[i].weights_) {
            file << '\t' << weight;
        }
        glm::vec4 position{point.x_, point.y_, point.z_, 1};
        for (const auto& morph : pose.morph_) {
            if (morph.z != colorRecord && morph.x < deltas.size() && i < deltas.size() - morph.x) {
                position += glm::vec4{glm::vec3{deltas[morph.x + i]}, 0} *
                            std::bit_cast<float>(morph.w);
            }
        }
        // Blend after applying morph position deltas, then put the result in world space.
        glm::vec4 local{};
        for (unsigned influence = 0; influence < 4; ++influence) {
            const auto joint = static_cast<std::size_t>(skin[i].joints_[influence]);
            if (joint >= palette.size()) {
                throw std::runtime_error("Skin state vertex refers to a missing palette joint");
            }
            local += (palette[joint] * position) * skin[i].weights_[influence];
        }
        const glm::vec4 world = draw.model_ * local;
        file << '\t' << world.x << '\t' << world.y << '\t' << world.z << '\n';
    }
}

}  // namespace

/**
 * @brief Capture the unculled character's skinned primitives in native submission state.
 * @param scene Animated character and its test lighting.
 * @param camera Camera used for the corresponding capture.
 * @param size Pixel dimensions of the corresponding capture.
 * @param path Destination for the topology, binding and deformed vertex data.
 */
void WriteSkinState(
    const Scene& scene, const Camera& camera, PixelSize size, const std::filesystem::path& path) {
    std::vector<Detail::Draw>            draws;
    std::vector<Detail::RasterMaterial> clipping;
    Detail::SceneLighting               lighting{};
    std::unique_ptr<Detail::ShadowPlan> shadows;
    const Detail::LodHistory            previousLods;
    Detail::LodHistory                  nextLods;
    static_cast<void>(Detail::AppendSceneDraws(
        scene, camera, float(size.width_) / float(size.height_), {1, 1, 0, 0},
        size, size, true, 1, size.height_, draws,
        clipping, lighting, shadows, previousLods, nextLods));

    std::ofstream file(path, std::ios::binary);
    file.imbue(std::locale::classic());
    file << std::setprecision(std::numeric_limits<float>::max_digits10);
    std::size_t meshes = 0;
    for (const auto& draw : draws) {
        if (draw.Palette().empty()) {
            continue;
        }
        const auto& mesh = static_cast<const Mesh&>(*draw.object_);
        // The glTF loader mounts each primitive under its authored mesh node.
        const auto& name = mesh.Parent()->name_;
        if (name.find_first_of("\t\r\n") != std::string::npos) {
            throw std::runtime_error("A test mesh node name contains a record delimiter");
        }
        file << "mesh\t" << name << '\n';
        WriteJoints(file, *mesh.skin_, draw);
        WriteVertices(file, draw);
        ++meshes;
    }
    file.close();
    if (!file || meshes == 0) {
        throw std::runtime_error("The character did not produce a writable skin snapshot");
    }
}

}  // namespace XOS::Nerion::test
