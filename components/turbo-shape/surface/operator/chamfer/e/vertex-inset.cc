/**
 * @file vertex-inset.cc
 * @brief Vertex inset for halfedge mesh.
 */

#include "vertex-inset.h"

#include "mesh-geometry.h"

#include <cmath>

namespace XOS::TS::Surface::Chamfer::E {

namespace {

/**
 * @brief Applies the as corner operation to the current selection.
 * @param item Item.
 * @return Borrowed pointer to the as corner, valid while its owner retains the storage.
 */
Vertex* AsCorner(InsetLayerItem* item) {
    if (nullptr == item) {
        return nullptr;
    }

    return std::get_if<Vertex>(item);
}

/**
 * @brief Applies the as corner operation to the current selection.
 * @param item Item.
 * @return Borrowed pointer to the as corner, valid while its owner retains the storage.
 */
const Vertex* AsCorner(const InsetLayerItem* item) {
    if (nullptr == item) {
        return nullptr;
    }

    return std::get_if<Vertex>(item);
}

/**
 * @brief Tests whether the chamfer editing is chain.
 * @param item Item.
 * @return True when the input is chain.
 */
bool IsChain(const InsetLayerItem* item) {
    return nullptr != item && std::holds_alternative<std::vector<Vertex>>(*item);
}

/**
 * @brief Applies the as chain operation to the current selection.
 * @param item Item.
 * @return Borrowed pointer to the as chain, valid while its owner retains the storage.
 */
std::vector<Vertex>* AsChain(InsetLayerItem* item) {
    if (!IsChain(item)) {
        return nullptr;
    }

    return &std::get<std::vector<Vertex>>(*item);
}

/**
 * @brief Applies the as chain operation to the current selection.
 * @param item Item.
 * @return Borrowed pointer to the as chain, valid while its owner retains the storage.
 */
const std::vector<Vertex>* AsChain(const InsetLayerItem* item) {
    if (!IsChain(item)) {
        return nullptr;
    }

    return &std::get<std::vector<Vertex>>(*item);
}

/**
 * @brief Applies the chain back operation to the current selection.
 * @param item Item.
 * @return Chain back.
 */
Vertex ChainBack(const InsetLayerItem* item) {
    const auto* chain = AsChain(item);
    if (nullptr == chain || chain->empty()) {
        return {};
    }

    return chain->back();
}

/**
 * @brief Applies the chain front operation to the current selection.
 * @param item Item.
 * @return Chain front.
 */
Vertex ChainFront(const InsetLayerItem* item) {
    const auto* chain = AsChain(item);
    if (nullptr == chain || chain->empty()) {
        return {};
    }

    return chain->front();
}

/**
 * @brief Applies the collapsed hub operation to the current selection.
 * @param vertices Vertex data in traversal order.
 * @return Collapsed hub.
 */
Vertex CollapsedHub(const std::vector<Vertex>& vertices) {
    if (vertices.empty()) {
        return {};
    }
    const auto hub = vertices.front();
    if (!hub.IsValid()) {
        return {};
    }

    for (const auto vertex : vertices) {
        if (vertex != hub) {
            return {};
        }
    }

    return hub;
}

/**
 * @brief Applies the quadratic bezier operation to the current selection.
 * @param a Vector in the active coordinate frame.
 * @param b Vector in the active coordinate frame.
 * @param c Third operand.
 * @param t Interpolation or ray parameter.
 * @return Quadratic bezier.
 */
glm::vec3 QuadraticBezier(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, float t) {
    const float inv = 1.0f - t;
    return inv * inv * a + 2.0f * inv * t * b + t * t * c;
}

/**
 * @brief Transforms the point.
 * @param matrix Transformation matrix.
 * @param point Point in model coordinates.
 * @return Transform point.
 */
glm::vec3 TransformPoint(const glm::mat4& matrix, const glm::vec3& point) {
    const auto value = matrix * glm::vec4(point, 1.0f);
    return {value.x, value.y, value.z};
}

/**
 * @brief Applies the center point operation to the current selection.
 * @param mesh Surface mesh borrowed for the operation.
 * @param vertices Vertex data in traversal order.
 * @param world World.
 * @return Center point.
 */
glm::vec3 CenterPoint(Mesh* mesh, std::span<const Vertex> vertices, const glm::mat4& world) {
    glm::vec3 center{0, 0, 0};
    if (nullptr == mesh || vertices.empty()) {
        return center;
    }

    for (const auto vertex : vertices) {
        center += TransformPoint(world, ToVec3(&mesh->GetPosition(vertex)));
    }

    return center / static_cast<float>(vertices.size());
}

/**
 * @brief Appends a polygon with the supplied corner order.
 * @param mesh Surface mesh borrowed for the operation.
 * @param vertices Vertex data in traversal order.
 * @return Handle of the requested face.
 */
Face AddFace(Mesh* mesh, const std::vector<Vertex>& vertices) {
    if (nullptr == mesh || vertices.size() < 3) {
        return {};
    }
    try {
        return mesh->AddFace(vertices);
    } catch (const std::exception&) {
        auto reversed = vertices;
        std::reverse(reversed.begin(), reversed.end());
        try {
            return mesh->AddFace(reversed);
        } catch (const std::exception&) {
            return {};
        }
    }
}

/**
 * @brief Connects the inset layers.
 * @param mesh Surface mesh borrowed for the operation.
 * @param layers Layers.
 * @param segmentsCount Number of segments along the generated profile.
 * @param newFaces New faces.
 * @return True if the requested operation succeeds.
 */
bool ConnectInsetLayers(
    Mesh*                  mesh,
    const InsetLayerStack* layers,
    size_t                 segmentsCount,
    std::vector<Face>*     newFaces) {
    if (nullptr == mesh || nullptr == layers || nullptr == newFaces || layers->empty()) {
        return false;
    }

    for (size_t layer = 0; layer + 1 < layers->size(); ++layer) {
        const auto& outer = (*layers)[layer];
        const auto& inner = (*layers)[layer + 1];

        std::vector<std::vector<Vertex>> cornerFaces;
        std::vector<std::vector<Vertex>> outerEdges;

        for (size_t i = 0; i < outer.size(); ++i) {
            if (IsChain(&outer[i])) {
                if (const auto* chain = AsChain(&outer[i])) {
                    outerEdges.emplace_back(*chain);
                }
                continue;
            }

            const size_t prevIndex = (i + outer.size() - 1) % outer.size();
            const size_t nextIndex = (i + 1) % outer.size();
            if (!IsChain(&outer[prevIndex]) || !IsChain(&outer[nextIndex])) {
                continue;
            }
            const auto* corner = AsCorner(&outer[i]);
            if (nullptr == corner || !corner->IsValid()) {
                continue;
            }
            cornerFaces.push_back({
                ChainBack(&outer[prevIndex]),
                *corner,
                ChainFront(&outer[nextIndex]),
            });
        }

        size_t cornerCount = 0;
        for (size_t i = 0; i < inner.size() && cornerCount < cornerFaces.size(); ++i) {
            if (IsChain(&inner[i])) {
                continue;
            }
            const auto* corner = AsCorner(&inner[i]);
            if (nullptr != corner && corner->IsValid()) {
                cornerFaces[cornerCount].push_back(*corner);
                ++cornerCount;
            }
        }

        std::vector<std::vector<Vertex>> innerEdges;
        for (size_t i = 0; i < inner.size(); ++i) {
            if (IsChain(&inner[i])) {
                continue;
            }
            const auto* corner = AsCorner(&inner[i]);
            if (nullptr == corner || !corner->IsValid()) {
                continue;
            }

            const size_t        nextIndex = (i + 1) % inner.size();
            std::vector<Vertex> group{*corner};
            if (IsChain(&inner[nextIndex])) {
                if (const auto* middle = AsChain(&inner[nextIndex])) {
                    group.insert(group.end(), middle->begin(), middle->end());
                }
                const size_t nextCornerIndex = (nextIndex + 1) % inner.size();
                if (const auto* nextCorner = AsCorner(&inner[nextCornerIndex])) {
                    group.push_back(*nextCorner);
                }
            } else if (const auto* nextCorner = AsCorner(&inner[nextIndex])) {
                group.push_back(*nextCorner);
            }
            innerEdges.push_back(std::move(group));
        }

        for (const auto& faceVertices : cornerFaces) {
            const auto face = AddFace(mesh, faceVertices);
            if (!face.IsValid()) {
                return false;
            }
            newFaces->push_back(face);
        }

        std::vector<std::vector<Vertex>> edgeFaces;
        for (size_t i = 0; i < outerEdges.size(); ++i) {
            if (i >= innerEdges.size()) {
                continue;
            }
            const auto& outerVertices = outerEdges[i];
            const auto& innerVertices = innerEdges[i];
            if (outerVertices.empty() || innerVertices.empty()) {
                continue;
            }

            const auto hub = CollapsedHub(innerVertices);
            if (hub.IsValid()) {
                for (size_t j = 0; j + 1 < outerVertices.size(); ++j) {
                    edgeFaces.push_back({outerVertices[j], outerVertices[j + 1], hub});
                }
                continue;
            }

            const size_t count = std::min(outerVertices.size(), innerVertices.size());
            for (size_t j = 0; j + 1 < count; ++j) {
                edgeFaces.push_back({
                    outerVertices[j],
                    outerVertices[j + 1],
                    innerVertices[j + 1],
                    innerVertices[j],
                });
            }
        }

        for (const auto& faceVertices : edgeFaces) {
            const auto face = AddFace(mesh, faceVertices);
            if (!face.IsValid()) {
                return false;
            }
            newFaces->push_back(face);
        }
    }

    if (segmentsCount % 2 != 0) {
        const auto&         last = layers->back();
        std::vector<Vertex> cap;
        cap.reserve(last.size());
        for (const auto& item : last) {
            const auto* corner = AsCorner(&item);
            if (nullptr == corner || !corner->IsValid()) {
                return false;
            }
            cap.push_back(*corner);
        }
        const auto face = AddFace(mesh, cap);
        if (!face.IsValid()) {
            return false;
        }
        newFaces->push_back(face);
    }

    return true;
}

}

/**
 * @brief Creates the inset subdivide vertices.
 * @param mesh Surface mesh borrowed for the operation.
 * @param orderEntries Order entries.
 * @param segmentsCount Number of segments along the generated profile.
 * @param targetPosition Target position.
 * @param newFaces New faces.
 * @return Create inset subdivide vertices.
 */
InsetLayerStack CreateInsetSubdivideVertices(
    Mesh*                            mesh,
    std::span<const InsetOrderEntry> orderEntries,
    size_t                           segmentsCount,
    const Point*                     targetPosition,
    std::vector<Face>*               newFaces) {
    InsetLayerStack layers;
    if (nullptr == mesh || nullptr == targetPosition || nullptr == newFaces ||
        orderEntries.empty() || segmentsCount < 1 || segmentsCount > 128 ||
        !std::isfinite((*targetPosition)[0]) || !std::isfinite((*targetPosition)[1]) ||
        !std::isfinite((*targetPosition)[2])) {
        return layers;
    }
    newFaces->clear();

    InsetLayer          orderLayer;
    std::vector<Vertex> faceVertices;
    for (const auto& entry : orderEntries) {
        if (const auto* vertex = std::get_if<Vertex>(&entry)) {
            if (!mesh->Available(*vertex)) {
                return {};
            }
            faceVertices.push_back(*vertex);
            orderLayer.push_back(*vertex);
            continue;
        }

        const auto&         chain = std::get<std::vector<Vertex>>(entry);
        std::vector<Vertex> vertices;
        vertices.reserve(chain.size());
        for (const auto vertex : chain) {
            if (!mesh->Available(vertex)) {
                return {};
            }
            vertices.push_back(vertex);
        }
        if (vertices.empty()) {
            return {};
        }
        orderLayer.push_back(std::move(vertices));
    }
    if (faceVertices.size() < 3) {
        return {};
    }
    layers.push_back(std::move(orderLayer));

    const auto   target      = ToVec3(targetPosition);
    const size_t layersCount = (segmentsCount - 1) / 2;
    for (size_t layer = 1; layer <= layersCount; ++layer) {
        InsetLayer   innerLayer;
        const size_t pointCount = segmentsCount - 2 * layer;
        for (size_t i = 0; i < faceVertices.size(); ++i) {
            innerLayer.push_back(mesh->AddVertex(ToPoint(&target)));

            std::vector<Vertex> edgeVertices;
            for (size_t j = 0; j + 1 < pointCount; ++j) {
                edgeVertices.push_back(mesh->AddVertex(ToPoint(&target)));
            }
            if (!edgeVertices.empty()) {
                innerLayer.push_back(std::move(edgeVertices));
            }
        }
        layers.push_back(std::move(innerLayer));
    }

    if (segmentsCount % 2 == 0) {
        const auto centerVertex = mesh->AddVertex(*targetPosition);
        InsetLayer centerLayer;
        for (size_t i = 0; i < faceVertices.size(); ++i) {
            centerLayer.push_back(centerVertex);
        }
        layers.push_back(std::move(centerLayer));
    }

    if (!ConnectInsetLayers(mesh, &layers, segmentsCount, newFaces)) {
        newFaces->clear();
        return {};
    }

    return layers;
}

/**
 * @brief Updates the inset subdivide vertices.
 * @param mesh Surface mesh borrowed for the operation.
 * @param layers Layers.
 * @param segmentsCount Number of segments along the generated profile.
 * @param targetPosition Target position.
 * @param objectWorld Object world.
 */
void UpdateInsetSubdivideVertices(
    Mesh*            mesh,
    InsetLayerStack* layers,
    size_t           segmentsCount,
    const Point*     targetPosition,
    const glm::mat4* objectWorld) {
    if (nullptr == mesh || nullptr == layers || layers->empty() || nullptr == targetPosition ||
        segmentsCount < 1 || segmentsCount > 128 || !std::isfinite((*targetPosition)[0]) ||
        !std::isfinite((*targetPosition)[1]) || !std::isfinite((*targetPosition)[2])) {
        return;
    }

    std::vector<Vertex> faceVertices;
    for (const auto& item : layers->front()) {
        if (const auto* vertex = AsCorner(&item)) {
            faceVertices.push_back(*vertex);
        }
    }
    if (faceVertices.empty()) {
        return;
    }

    const auto  world       = nullptr == objectWorld ? glm::mat4(1.0f) : *objectWorld;
    const float determinant = glm::determinant(world);
    if (!std::isfinite(determinant) || std::abs(determinant) <= 1e-8f) {
        return;
    }
    const auto inverseWorld = glm::inverse(world);
    for (size_t column = 0; column < 4; ++column) {
        for (size_t row = 0; row < 4; ++row) {
            if (!std::isfinite(world[column][row]) || !std::isfinite(inverseWorld[column][row])) {
                return;
            }
        }
    }
    const auto  center         = CenterPoint(mesh, faceVertices, world);
    const auto  target         = TransformPoint(world, ToVec3(targetPosition));
    const auto  toTarget       = target - center;
    const float targetDistance = glm::length(toTarget);
    auto faceNormal = targetDistance > 1e-20f ? toTarget / targetDistance : glm::vec3{0, 1, 0};

    const float  bulgeAmount    = targetDistance * 0.5f;
    const auto   curvedCenter   = center + faceNormal * bulgeAmount;
    const float  value          = (segmentsCount % 2 == 0) ? 1.0f : 0.5f;
    const size_t layersCount    = (segmentsCount - 1) / 2;
    const size_t expectedLayers = 1 + layersCount + (segmentsCount % 2 == 0 ? 1 : 0);
    if (layers->size() != expectedLayers) {
        return;
    }
    const size_t faceCount = faceVertices.size();

    for (size_t layer = 1; layer <= layersCount; ++layer) {
        auto&        innerLayer = (*layers)[layer];
        auto&        outerLayer = (*layers)[layer - 1];
        const size_t pointCount = segmentsCount - 2 * layer;
        const bool   hasEdges   = pointCount > 1;
        const size_t stride     = hasEdges ? 2 : 1;
        const float  tBez = static_cast<float>(layer) / (static_cast<float>(layersCount) + value);

        for (size_t vIndex = 0; vIndex < faceCount; ++vIndex) {
            const auto vertexA = faceVertices[vIndex];
            const auto vertexB = faceVertices[(vIndex + 1) % faceCount];
            if (!mesh->Available(vertexA) || !mesh->Available(vertexB)) {
                continue;
            }

            const auto aPosition = TransformPoint(world, ToVec3(&mesh->GetPosition(vertexA)));
            const auto bPosition = TransformPoint(world, ToVec3(&mesh->GetPosition(vertexB)));
            const auto controlA =
                glm::mix(aPosition, curvedCenter, 0.5f) + faceNormal * (bulgeAmount * 0.5f);
            const auto controlB =
                glm::mix(bPosition, curvedCenter, 0.5f) + faceNormal * (bulgeAmount * 0.5f);
            const auto offsetA = QuadraticBezier(aPosition, controlA, curvedCenter, tBez);
            const auto offsetB = QuadraticBezier(bPosition, controlB, curvedCenter, tBez);

            const size_t cornerIndex = vIndex * stride;
            if (cornerIndex < innerLayer.size()) {
                if (auto* corner = AsCorner(&innerLayer[cornerIndex])) {
                    const auto local = TransformPoint(inverseWorld, offsetA);
                    mesh->SetPosition(*corner, ToPoint(&local));
                }
            }

            const size_t outerGroupIndex = vIndex * 2 + 1;
            if (outerGroupIndex >= outerLayer.size() || !IsChain(&outerLayer[outerGroupIndex])) {
                continue;
            }
            const auto* outerGroup = AsChain(&outerLayer[outerGroupIndex]);
            if (nullptr == outerGroup || outerGroup->empty()) {
                continue;
            }

            const auto displacementA =
                offsetA - TransformPoint(world, ToVec3(&mesh->GetPosition(outerGroup->front())));
            const auto displacementB =
                offsetB - TransformPoint(world, ToVec3(&mesh->GetPosition(outerGroup->back())));

            const size_t innerGroupIndex = vIndex * 2 + 1;
            if (innerGroupIndex >= innerLayer.size() || !IsChain(&innerLayer[innerGroupIndex])) {
                continue;
            }
            auto* edgeGroup = AsChain(&innerLayer[innerGroupIndex]);
            if (nullptr == edgeGroup) {
                continue;
            }

            for (size_t i = 0; i + 1 < pointCount; ++i) {
                const float edgeT = static_cast<float>(i + 1) / static_cast<float>(pointCount);
                if (i + 1 >= outerGroup->size() || i >= edgeGroup->size()) {
                    break;
                }
                const auto outerPoint =
                    TransformPoint(world, ToVec3(&mesh->GetPosition((*outerGroup)[i + 1])));
                const auto displacement = glm::mix(displacementA, displacementB, edgeT);
                const auto innerPoint   = outerPoint + displacement;
                const auto local        = TransformPoint(inverseWorld, innerPoint);
                mesh->SetPosition((*edgeGroup)[i], ToPoint(&local));
            }
        }
    }

    if (segmentsCount % 2 == 0) {
        auto& centerLayer = (*layers)[layersCount + 1];
        if (!centerLayer.empty()) {
            if (auto* centerVertex = AsCorner(&centerLayer.front())) {
                const auto local = TransformPoint(inverseWorld, curvedCenter);
                mesh->SetPosition(*centerVertex, ToPoint(&local));
            }
        }
    }
}

}
