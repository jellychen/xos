/**
 * @file subdivision.cc
 * @brief Refines packed polygon control nets and retains optional UV channels on native soups.
 */

#include "modules.h"

#include "subdivision/subdivision.h"

#ifdef TS_HAS_SOUP
#include "soup/soup.h"
#include "soup/subdivision/subdivision.h"
#endif

namespace XOS::TS::Scripter::Detail {

namespace {

/**
 * @brief Applies the native stencil plan to a checked, possibly open control net.
 * @param points Positions, copied once into packed XYZ storage.
 * @param faces Zero-based face loops.
 * @param args Optional positive refinement level.
 * @return Child coordinates and ordered quad loops.
 * @throws std::exception When indices, topology or the level are invalid.
 */
std::pair<Points, Faces>
Refine(const Points& points, const Faces& faces, const Py::Arguments& args) {
    CheckArguments(args, {"levels"});
    const auto            count = CheckPolygons(points, faces);
    std::vector<float>    xyz;
    std::vector<uint32_t> degrees, corners;
    xyz.reserve(3 * points.size());
    degrees.reserve(faces.size());
    corners.reserve(count);
    for (const auto& p : points) {
        xyz.insert(xyz.end(), p.begin(), p.end());
    }
    for (const auto& face : faces) {
        degrees.push_back(uint32_t(face.size()));
        corners.insert(corners.end(), face.begin(), face.end());
    }

    Parallel::Subdivision             plan;
    const Parallel::Subdivision::Desc input{
        uint32_t(points.size()),
        uint32_t(faces.size()),
        xyz.data(),
        degrees.data(),
        corners.data(),
        true};
    if (!plan.CheckAndExec(input, args.GetOr(0, "levels", 1))) {
        throw std::runtime_error("invalid subdivision control net or level");
    }
    Points output;
    output.reserve(plan.nverts_);
    for (size_t i = 0; i < plan.nverts_; ++i) {
        const auto& v = plan.verts_.Data()[i];
        output.push_back({v.x, v.y, v.z});
    }
    Faces cells;
    cells.reserve(plan.nfaces_);
    for (size_t i = 0; i < plan.nfaces_; ++i) {
        const auto* begin = plan.vert_indices_.Data() + 4 * i;
        cells.emplace_back(begin, begin + 4);
    }
    return {std::move(output), std::move(cells)};
}

}

/**
 * @brief Registers the control-net evaluator and checked solid subdivision.
 * @param module Python package receiving the bindings.
 * @param types Native classes registered in the same interpreter.
 * @throws std::exception If the interpreter rejects a binding.
 */
void BindSubdivision(const Py::Object& module, Types& types) {
    module.Bind<&Refine>("refine");
#ifdef TS_HAS_SOUP
    module.Bind(
        "catmull_clark", [type = types.soup_](const Polygon& mesh, const Py::Arguments& args) {
            CheckArguments(args, {"levels"});
            auto result = std::make_shared<Soup>();
            if (!SoupSubdivision::Perform(mesh.get(), result.get(), args.GetOr(0, "levels", 1))) {
                throw std::runtime_error("subdivision failed");
            }
            return SolidSoup(type, std::move(result));
        });
#else
    static_cast<void>(types);
#endif
}

}
