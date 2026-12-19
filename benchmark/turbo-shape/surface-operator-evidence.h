/**
 * @file surface-operator-evidence.h
 * @brief Serializes comparable live mesh geometry independently of kernel storage.
 */

#ifndef TS_TEST_SURFACE_OPERATOR_EVIDENCE_H
#define TS_TEST_SURFACE_OPERATOR_EVIDENCE_H

#include "surface-sample.h"

#include <iomanip>
#include <limits>
#include <sstream>
#include <string>

namespace XOS::TS::Test {

/**
 * @brief Retains directed rings and authored vertex UVs, without relying on face slot order.
 * @param mesh Read-only fixture with valid face cycles.
 * @return A single CSV-safe field with round-trippable coordinates.
 */
inline std::string OperatorGeometry(const Surface::Mesh& mesh) {
    using namespace Surface;
    std::ostringstream out;
    out << std::setprecision(std::numeric_limits<Scalar>::max_digits10);
    const auto uv = mesh.GetVertexProperty<TexCoord>("v:tex");
    for (auto v : mesh.Vertices()) {
        const auto& p = mesh.GetPosition(v);
        out << 'v' << v.Index() << ' ' << p[0] << ' ' << p[1] << ' ' << p[2];
        if (uv) {
            out << ' ' << uv[v][0] << ' ' << uv[v][1];
        }
        out << ';';
    }
    for (auto face : mesh.Faces()) {
        out << 'f';
        for (auto vertex : mesh.Vertices(face)) {
            out << ' ' << vertex.Index();
        }
        out << ';';
    }
    return out.str();
}

}

#endif
