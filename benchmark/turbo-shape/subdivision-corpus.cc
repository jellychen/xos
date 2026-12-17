/**
 * @file subdivision-corpus.cc
 * @brief Emits vertex positions and indices for three levels of six subdivision fixtures.
 */

#include <subdivision/subdivision.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace XOS::TS::Parallel;

/**
 * @brief Samples a nonplanar control cage so each output depends on the stencil weights.
 * @param sizes Control polygon degrees in face order.
 * @param indices Control vertex indices around each face.
 * @param level Number of Catmull-Clark refinement steps.
 */
void Evaluate(std::vector<unsigned> sizes, std::vector<unsigned> indices, int level) {
    unsigned           n = *std::max_element(indices.begin(), indices.end()) + 1;
    std::vector<float> pos(3 * n);
    for (unsigned i = 0; i < n; i++) {
        pos[3 * i]     = i;
        pos[3 * i + 1] = i * i;
        pos[3 * i + 2] = std::sin(i * 0.13);
    }
    Subdivision sub;
    if (!sub.CheckAndExec(
            {n, (unsigned)sizes.size(), pos.data(), sizes.data(), indices.data(), false}, level)) {
        std::abort();
    }
    printf("%d %u %u\n", level, sub.nverts_, sub.nfaces_);
    for (unsigned i = 0; i < sub.nverts_; ++i) {
        auto p = sub.verts_.Data()[i];
        printf("%.8g,%.8g,%.8g ", p.x, p.y, p.z);
    }
    puts("");
    for (unsigned i = 0; i < sub.nfaces_; ++i) {
        auto p = sub.vert_indices_.Data() + 4 * i;
        printf("%u,%u,%u,%u ", p[0], p[1], p[2], p[3]);
    }
    puts("");
}

/**
 * @brief Writes deterministic subdivision cases for comparison with the reference data.
 * @return Zero when the checks complete successfully.
 */
int main() {
    for (int level = 1; level < 4; ++level) {
        Evaluate({4}, {0, 1, 2, 3}, level);
        Evaluate({3}, {0, 1, 2}, level);
        Evaluate({5}, {0, 1, 2, 3, 4}, level);
        Evaluate({4, 4}, {0, 1, 4, 3, 1, 2, 5, 4}, level);
        Evaluate({3, 3, 3, 3}, {0, 1, 2, 0, 3, 1, 1, 3, 2, 2, 3, 0}, level);
        Evaluate(
            {4, 4, 4, 4, 4, 4},
            {0, 2, 3, 1, 4, 5, 7, 6, 0, 4, 6, 2, 1, 3, 7, 5, 0, 1, 5, 4, 2, 6, 7, 3},
            level);
    }
}
