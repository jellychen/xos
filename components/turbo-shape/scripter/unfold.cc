/**
 * @file unfold.cc
 * @brief Binds UV chart construction and seam-aware assignment of face-varying coordinates.
 */

#include "modules.h"

#include "unfold/uv.h"

#ifdef TS_HAS_SOUP
#include "soup/parameterization/uv.h"
#include "soup/soup-stitched-edges.h"
#include "soup/soup.h"
#endif

namespace XOS::TS::Scripter::Detail {

namespace {

using Seams = std::vector<std::array<uint32_t, 2>>;

/**
 * @brief Reads seams after checking both endpoints against the original positions.
 * @param args Arguments after the mesh description.
 * @param count Number of available vertex indices.
 * @return Independent array of control edge pairs.
 * @throws std::exception If an endpoint is out of range or an edge is collapsed.
 */
Seams ReadSeams(const Py::Arguments& args, size_t count) {
    CheckArguments(args, {"seams"});
    auto seams = args.GetOr<Seams>(0, "seams", {});
    for (const auto& [a, b] : seams) {
        if (a >= count || b >= count || a == b) {
            throw std::out_of_range("invalid seam endpoint");
        }
    }
    return seams;
}

/**
 * @brief Keeps all coordinate and corner storage stable for the native UV solver.
 * @param points Control positions.
 * @param faces Source polygon rings.
 * @param args Optional seams as vertex pairs.
 * @return Texture coordinates in flattened face-corner order.
 * @throws std::exception If chart construction or parameterization fails.
 */
std::vector<std::array<float, 2>>
Solve(const Points& points, const Faces& faces, const Py::Arguments& args) {
    const auto                        count = CheckPolygons(points, faces);
    auto                              seams = ReadSeams(args, points.size());
    std::vector<std::array<float, 2>> output(count);
    std::vector<const float*>         xyz;
    std::vector<float*>               uv;
    UV                                solver;
    solver.GeoBegin();
    size_t offset = 0;
    for (size_t i = 0; i < faces.size(); ++i) {
        const auto& loop = faces[i];
        xyz.resize(loop.size());
        uv.resize(loop.size());
        for (size_t j = 0; j < loop.size(); ++j) {
            xyz[j] = points[loop[j]].data();
            uv[j]  = output[offset++].data();
        }
        solver.GeoAddFace(uint32_t(i), loop.size(), loop.data(), xyz.data(), uv.data());
    }
    for (auto& seam : seams) {
        solver.GeoSetSeam(seam.data());
    }
    solver.GeoEnd(true, true);
    if (!solver.TrySolve() || solver.FailedCount()) {
        throw std::runtime_error("UV chart solve failed");
    }
    return output;
}

}

/**
 * @brief Registers direct UV output and non-destructive soup parameterization.
 * @param module Python package receiving the bindings.
 * @param types Native classes registered in the same interpreter.
 * @throws std::exception If the interpreter rejects a binding.
 */
void BindUnfold(const Py::Object& module, Types& types) {
    module.Bind<&Solve>("solve");
#ifdef TS_HAS_SOUP
    module.Bind("unwrap", [type = types.soup_](const Polygon& source, const Py::Arguments& args) {
        SoupStitchedEdges edges;
        for (const auto& [a, b] : ReadSeams(args, source->VerticesCount())) {
            edges.Add(a, b);
        }
        auto result = source->Duplicate();
        if (!result || !IsEmbedded(*result, false) || !SoupUV(result.get()).Accurate(&edges)) {
            throw std::runtime_error("soup unwrap failed");
        }
        return type.Wrap(std::move(result));
    });
#else
    static_cast<void>(types);
#endif
}

}
