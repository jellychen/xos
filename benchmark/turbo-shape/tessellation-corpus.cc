/**
 * @file tessellation-corpus.cc
 * @brief Emits winding, vertex remapping and crease normals for 1,014 polygon cases.
 */

#include <soup/tess/tess.h>
#include <soup/soup-builder.h>
#include <soup/embedded/shapes.h>
#include <soup/soup.h>

#include <vector>
#include <cstdio>
#include <cmath>
using namespace XOS::TS;

/**
 * @brief Compares smooth and creased normals at the five angular thresholds.
 * @param mesh Closed polygon soup shared by all six runs.
 */
void Emit(const std::shared_ptr<Soup>& mesh) {
    for (int angle : {-1, 0, 45, 90, 135, 180}) {
        SoupTess t;
        if (!t.Build(mesh, angle, angle >= 0)) {
            printf("failed\n");
            continue;
        }
        printf("%zu %zu ", t.Vertices().size(), t.Indices().size());
        for (auto x : t.Indices()) {
            printf("%u,", static_cast<unsigned>(x));
        }
        printf(" ");
        for (auto x : t.SourceVertexIndices()) {
            printf("%u,", static_cast<unsigned>(x));
        }
        printf(" ");
        for (auto v : t.VerticesNormal()) {
            printf("%.9g,%.9g,%.9g,", v.x, v.y, v.z);
        }
        puts("");
    }
}

/**
 * @brief Writes deterministic tessellation cases for comparison with the reference data.
 * @return Zero when the checks complete successfully.
 */
int main() {
    auto cube = std::make_shared<Soup>();
    SoupShapes::Cube(cube.get(), 2, 2, 2);
    Emit(cube);
    for (int n = 3; n < 45; ++n) {
        for (int winding : {-1, 1}) {
            for (bool concave : {false, true}) {
                SoupBuilder b(n + 1, n * 4, n + 1);
                for (int i = 0; i < n; i++) {
                    float a = winding * 6.28318530718 * i / n, r = (concave && i % 2) ? 0.4f : 1.f;
                    auto  v                      = b.Vertices() + i * 3;
                    v[0]                         = r * std::cos(a);
                    v[1]                         = r * std::sin(a);
                    v[2]                         = 0;
                    b.FacesIndices()[i]          = i;
                    b.FacesIndicesCount()[i + 1] = 3;
                    auto j                       = b.FacesIndices() + n + 3 * i;
                    j[0]                         = (i + 1) % n;
                    j[1]                         = i;
                    j[2]                         = n;
                }
                auto top                 = b.Vertices() + 3 * n;
                top[0]                   = 0;
                top[1]                   = 0;
                top[2]                   = 0.9f;
                b.FacesIndicesCount()[0] = n;
                Emit(b.Create());
            }
        }
    }
}
