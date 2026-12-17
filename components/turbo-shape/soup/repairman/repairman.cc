/**
 * @file repairman.cc
 * @brief Repairman for polygon soup.
 */

#include "repairman.h"

#include "surface/mesh.h"
#include "surface/manifold/builder.h"
#include "soup/soup-creator.h"
#include "soup/soup-face-iterator.h"

namespace XOS::TS {

/**
 * @brief Retains shared ownership of the soup for the lifetime of this soup repairman.
 * @param soup Shared soup handle.
 */
SoupRepairman::SoupRepairman(std::shared_ptr<Soup> soup) {
    soup_ = std::move(soup);
}

/**
 * @brief Reconstructs triangle connectivity through the manifold builder.
 * @return Repaired triangle soup, or null for empty input or a failed reconstruction.
 * @throws std::runtime_error If a face is not triangular.
 */
std::shared_ptr<Soup> SoupRepairman::Remesh0() {
    if (!soup_ || soup_->Empty()) {
        return {};
    }

    const auto vc = soup_->VerticesCount();
    const auto fc = soup_->FacesCount();
    if (vc <= 0 || fc <= 0) {
        return {};
    }

    Surface::Mesh              mesh;
    Surface::Manifold::Builder builder(&mesh);

    builder.BeginSurface();

    const auto& vertices = soup_->vertices_;
    for (size_t i = 0; i < vc; ++i) {
        const auto& v = vertices.At(i);
        builder.AddVertex(v.x, v.y, v.z);
    }

    SoupFaceIterator faceIter(soup_.get());
    while (true) {
        const auto buffer = faceIter.GetVerticesIndicesBuffer();
        const auto count  = faceIter.GetVerticesCount();
        if (3 != count) {
            throw std::runtime_error("face indices count must be 3");
        }

        const auto i0 = buffer[0];
        const auto i1 = buffer[1];
        const auto i2 = buffer[2];
        builder.AddTriangle(Surface::Vertex(i0), Surface::Vertex(i1), Surface::Vertex(i2));
        if (!faceIter.Next()) {
            break;
        }
    }

    builder.EndSurface();

    SoupCreator creator;

    std::vector<uint32_t> vertexIndices;
    vertexIndices.resize(mesh.VerticesSize(), 0);

    for (const auto& v : mesh.Vertices()) {
        assert(mesh.IsValid(v) && !mesh.IsDeleted(v));
        const auto& p            = mesh.GetPosition(v);
        vertexIndices[v.Index()] = creator.AddVertex(p[0], p[1], p[2]);
    }

    std::vector<uint32_t> faceIndices;
    faceIndices.reserve(32);
    for (const auto& f : mesh.Faces()) {
        assert(mesh.IsValid(f) && !mesh.IsDeleted(f));
        faceIndices.clear();
        for (const auto& v : mesh.Vertices(f)) {
            faceIndices.emplace_back(vertexIndices[v.Index()]);
        }

        if (faceIndices.size() < 3) {
            continue;
        }
        creator.AddFace(faceIndices.data(), faceIndices.size());
    }

    return creator.Build();
}

/**
 * @brief Rebuilds an indexed triangle soup using the manifold builder.
 * @param soup Shared soup handle.
 * @return Repaired triangle soup, or null for empty input or a failed reconstruction.
 * @throws std::runtime_error If a face is not triangular.
 */
std::shared_ptr<Soup> SoupRepairman::TryRemesh0(std::shared_ptr<Soup> soup) {
    SoupRepairman repairmane(std::move(soup));
    return repairmane.Remesh0();
}

}
