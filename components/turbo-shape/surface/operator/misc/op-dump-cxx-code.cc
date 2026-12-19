/**
 * @file op-dump-cxx-code.cc
 * @brief Writes dense C++ mesh arrays while preserving the valence of large polygons.
 */

#include "op.h"

#include <algorithm>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <vector>

namespace XOS::TS::Surface::MiscOps {

/**
 * @brief Streams live positions and indices in mesh order, skipping deleted slots.
 * @return False on an output error.
 * @throws std::runtime_error If the caller has released the active mesh.
 */
bool OP::DumpCxxCode() const {
    if (!mesh_) {
        throw std::runtime_error("Missing mesh for C++ export");
    }

    std::vector<size_t> indices(mesh_->VerticesSize());
    std::vector<size_t> counts;
    counts.reserve(mesh_->FacesCount());

    size_t offset = 0;
    std::printf("const float vb[] = {\n");
    for (auto v : mesh_->Vertices()) {
        indices[v.Index()] = offset++;
        const auto& point  = mesh_->GetPosition(v);
        std::printf("%.9g, %.9g, %.9g, ", double(point[0]), double(point[1]), double(point[2]));
    }

    const bool wide = offset > std::numeric_limits<uint32_t>::max();
    std::printf("\n};\n\nconst %s fb[] = {\n", wide ? "uint64_t" : "uint32_t");
    size_t largest = 0;
    for (auto face : mesh_->Faces()) {
        size_t count = 0;
        for (auto v : mesh_->Vertices(face)) {
            std::printf("%zu, ", indices[v.Index()]);
            ++count;
        }
        counts.push_back(count);
        largest = std::max(largest, count);
    }

    /*
     * Retain the byte array for ordinary polygons. Choose a wider type before
     * emitting any counts so a 256-corner face can never wrap back to zero.
     */
    const char* type = largest <= std::numeric_limits<uint8_t>::max()    ? "uint8_t"
                       : largest <= std::numeric_limits<uint32_t>::max() ? "uint32_t"
                                                                         : "uint64_t";
    std::printf("\n};\n\nconst %s fv[] = {\n", type);
    for (const auto count : counts) {
        std::printf("%zu, ", count);
    }
    std::printf("\n};\n\n");
    return std::ferror(stdout) == 0;
}

}
