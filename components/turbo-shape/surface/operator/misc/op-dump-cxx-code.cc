/**
 * @file op-dump-cxx-code.cc
 * @brief Op dump cxx code for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::MiscOps {

/**
 * @brief Dumps the cxx code.
 * @return True if the requested operation succeeds.
 * @throws std::runtime_error Mesh_ is invalidate.
 */
bool OP::DumpCxxCode() const {
    if (!mesh_) {
        throw std::runtime_error("mesh_ is invalidate");
    }

    std::vector<uint32_t> outVertexIndex;
    std::vector<float>    outVertexBuffer;
    std::vector<uint32_t> outFaceIndices;
    std::vector<uint8_t>  outFaceVertexCount;

    outVertexIndex.resize(mesh_->VerticesSize());
    uint32_t offset = 0;
    for (const auto& v : mesh_->Vertices()) {
        if (!mesh_->IsValid(v) || mesh_->IsDeleted(v)) {
            continue;
        }
        outVertexIndex[v.Index()] = offset++;

        const auto& position = mesh_->GetPosition(v);
        outVertexBuffer.emplace_back(position[0]);
        outVertexBuffer.emplace_back(position[1]);
        outVertexBuffer.emplace_back(position[2]);
    }

    for (const auto& f : mesh_->Faces()) {
        if (!mesh_->IsValid(f) || mesh_->IsDeleted(f)) {
            continue;
        }

        uint8_t vertexCount = 0;
        for (const auto& v : mesh_->Vertices(f)) {
            assert(mesh_->IsValid(v) && !mesh_->IsDeleted(v));
            vertexCount++;
            outFaceIndices.emplace_back(outVertexIndex[v.Index()]);
        }
        outFaceVertexCount.emplace_back(vertexCount);
    }

    printf("const float vb[] = {\n");
    {
        for (int i = 0; i < outVertexBuffer.size(); ++i) {
            printf("%f, ", outVertexBuffer[i]);
        }
        printf("\n");
    }
    printf("};\n\n");

    printf("const uint32_t fb[] = {\n");
    {
        for (int i = 0; i < outFaceIndices.size(); ++i) {
            printf("%d, ", outFaceIndices[i]);
        }
        printf("\n");
    }
    printf("};\n\n");

    printf("const uint8_t fv[] = {\n");
    {
        for (int i = 0; i < outFaceVertexCount.size(); ++i) {
            printf("%d, ", outFaceVertexCount[i]);
        }
        printf("\n");
    }
    printf("};\n\n");

    return true;
}

}
