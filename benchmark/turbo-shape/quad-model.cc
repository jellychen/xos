/**
 * @file quad-model.cc
 * @brief Reports solid reconstruction results on user-supplied model files.
 */

#include <convert/soup.h>
#include <soup/io/io.h>
#include <surface/doctor/doctor.h>
#include <tris/quad.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>

namespace {
using namespace XOS::TS;

/**
 * @brief Measures input validity, reconstruction, error and the independent halfedge check.
 * @param path Model to import with the kernel's own surface reader.
 * @return True if all requested resolutions passed.
 */
bool Run(const std::filesystem::path& path) {
    std::string reason;
    auto        model = SoupIO::LoadFile(path, {}, &reason);
    if (!model || !model->Check()) {
        std::fprintf(stderr, "%s %s\n", path.c_str(), reason.c_str());
        return false;
    }
    auto input = Tris::MakeFromSoup(model.get());
    if (!input || !input->IsManifold(true)) {
        std::printf("%s open-or-nonmanifold\n", path.filename().c_str());
        return false;
    }
    const auto source = Convert::SoupConversion::ToMesh(model.get());
    if (source) {
        const auto report = Surface::Doctor::Inspect(*source);
        std::printf(
            "%s source_closed=%d intersections=%zu degenerate=%zu\n",
            path.filename().c_str(),
            int(report.watertight_),
            report.intersections_.size(),
            report.degenerate_faces_.size());
    }
    const auto count = input->IndicesCount() / 3;
    TrisQuad   converter(input);
    bool       complete = true;
    for (const size_t limit : {size_t(0), 3 * count, count, count / 2, count / 4}) {
        const auto   start   = std::chrono::steady_clock::now();
        const bool   success = limit ? converter.Convert(limit) : converter.Convert();
        const double ms =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
                .count();
        const auto r     = converter.Report();
        bool       clean = false;
        if (success) {
            auto mesh = Convert::SoupConversion::ToMesh(converter.GetSoup().get());
            clean     = mesh && mesh->FacesCount() == r.faces_ &&
                    mesh->VerticesCount() == converter.GetSoup()->VerticesCount() &&
                    Surface::Doctor::Inspect(*mesh).IsClean();
        }
        std::printf(
            "%s triangles=%zu limit=%zu estimate=%zu status=%d clean=%d quads=%zu cv=%.4f jac=%.4f "
            "volume=%.6f distance=%.6f ms=%.2f\n",
            path.filename().c_str(),
            count,
            limit,
            r.estimated_faces_,
            int(r.status_),
            int(clean),
            success ? r.faces_ : 0,
            r.edge_cv_,
            r.min_jacobian_,
            r.volume_error_,
            r.scale_ ? std::max(r.source_error_, r.result_error_) / r.scale_ : 0,
            ms);
        std::fflush(stdout);
        complete &=
            success && clean && r.faces_ <= r.face_limit_ && (!limit || r.face_limit_ == limit);
    }
    return complete;
}
}

/**
 * @brief Processes local assets without bundling external model data.
 * @param argc Number of command-line arguments.
 * @param argv Model filenames following the executable.
 * @return Nonzero for a rejected input, result, or requested budget.
 */
int main(int argc, char** argv) {
    bool ok = argc > 1;
    for (int i = 1; i < argc; ++i) {
        ok &= Run(argv[i]);
    }
    return ok ? 0 : 1;
}
