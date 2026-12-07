/**
 * @file fbx-loader.cc
 * @brief Imports FBX geometry, hierarchy and bind poses into renderer scene objects.
 */

#include "fbx-loader.h"
#include "clip-reader.h"
#include "graph.h"
#include "mesh-builder.h"
#include "transform.h"

#include <fstream>
#include <numbers>
#include <stdexcept>

namespace XOS::Nerion {
namespace {

/**
 * @brief Keep encoded bytes alive for the entire import while enforcing a bounded file allocation.
 * @param path Local filesystem path for this operation.
 * @return Owning copy of the file bytes.
 */
std::vector<std::uint8_t> ReadFile(const std::filesystem::path& path) {
    constexpr auto maxBytes = 512 * 1024 * 1024;
    std::ifstream  stream(path, std::ios::binary | std::ios::ate);
    const auto     length = stream.tellg();
    if (length <= 0 || length > maxBytes) {
        throw std::invalid_argument("FBX file is unavailable, empty or exceeds the import limit");
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(length));
    stream.seekg(0);
    if (!stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(length))) {
        throw std::runtime_error("Could not read the complete FBX file");
    }
    return bytes;
}

}  // namespace

/**
 * @brief Load a local binary or ASCII FBX and resolve its textures relative to the file.
 * @param path Filesystem path to the local asset or output file.
 * @param range Select source keys or the authored take window for animation clips.
 * @return Imported model asset with its scene, materials and any supported animations.
 */
ModelAsset FBXLoader::Load(const std::filesystem::path& path, ClipRange range) const {
    using namespace Detail::fbx;
    const auto  bytes = ReadFile(path);
    const auto  file  = IsBinary(bytes)
                            ? ReadBinary(bytes)
                            : ReadAscii({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
    const Graph graph{file};
    auto        root = std::make_shared<Group>();
    root->name_      = path.stem().string();

    // Instantiate model identities first because FBX connection records can reference later models
    // and joints.
    ModelNodes nodes;
    for (const auto& model : graph.Objects()) {
        if (model.name_ != "Model") {
            continue;
        }
        auto node      = std::make_shared<Group>();
        node->name_    = Name(model);
        node->matrix_  = MatrixArray(LocalMatrix(ReadTransformSource(model)));
        node->visible_ = Number(model, "Visibility", 1) > 0;
        nodes.emplace(model.Integer(), std::move(node));
    }
    if (nodes.empty()) {
        throw std::invalid_argument("FBX file has no supported scene models");
    }

    // Resolve the complete hierarchy before reading any mesh-space bind pose.
    for (const auto& model : graph.Objects()) {
        if (model.name_ != "Model") {
            continue;
        }
        const auto  id     = model.Integer();
        const auto& node   = nodes.at(id);
        auto        parent = root;
        // Property links may connect materials and controls. Only unqualified model links define
        // hierarchy.
        for (const auto& link : graph.Parents(id)) {
            if (const auto found = nodes.find(link.object_);
                found != nodes.end() && link.property_.empty()) {
                if (parent != root) {
                    throw std::invalid_argument("FBX model has multiple parent models");
                }
                parent = found->second;
            }
        }
        parent->Add(node);
    }

    MaterialLibrary materials{graph, path.parent_path()};
    MorphBindings   morphs;
    for (const auto& model : graph.Objects()) {
        if (model.name_ != "Model") {
            continue;
        }
        // A model can carry multiple linked mesh geometries, all using the already resolved
        // transform.
        for (const auto& link : graph.Children(model.Integer())) {
            if (const auto* geometry = graph.Object(link.object_, "Geometry");
                geometry && geometry->String(2) == "Mesh") {
                BuildMesh(graph, nodes, model, *geometry, materials, morphs);
            }
        }
    }
    if (const auto* settings = file.Find("GlobalSettings");
        settings && Number(*settings, "UpAxis", 1) == 2) {
        // Keep the bind matrices in source coordinates. The completed hierarchy supplies Y-up.
        root->rotation_.x_ = -std::numbers::pi_v<float> / 2;
    }
    return {std::move(root), ReadClips(graph, nodes, morphs, range)};
}

}  // namespace XOS::Nerion
