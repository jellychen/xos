/**
 * @file quad-atlas-perf.cc
 * @brief Times full organic conversions and optional repeated audits on deterministic solids.
 */

#include "quad-cases.h"

#include <convert/soup.h>
#include <surface/doctor/doctor.h>
#include <tris/quad.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <string_view>

namespace {
using namespace XOS::TS;

/**
 * @brief Parses an unsigned decimal command argument.
 * @param text Numeric argument.
 * @param value Parsed nonnegative value.
 * @return True for an in-range integer without trailing characters.
 */
bool Read(std::string_view text, unsigned& value) {
    const auto last         = text.data() + text.size();
    const auto [end, error] = std::from_chars(text.data(), last, value);
    return error == std::errc{} && end == last;
}

/**
 * @brief Independently inspects the final mesh and exports it for exact comparison.
 * @param mesh Complete packed surface returned by the converter.
 * @param path Destination for ordered positions and oriented quads.
 * @return True for an embedded, watertight result written without truncating floats.
 */
bool CheckAndWrite(Soup& mesh, const char* path) {
    const auto surface = Convert::SoupConversion::ToMesh(&mesh);
    if (!surface || surface->FacesCount() != mesh.FacesCount() ||
        !Surface::Doctor::Inspect(*surface).IsClean()) {
        return false;
    }
    std::ofstream output(path);
    output << std::setprecision(std::numeric_limits<float>::max_digits10);
    for (auto p : mesh.Vertices().View()) {
        output << "v " << p.x << " " << p.y << " " << p.z << "\n";
    }
    const auto ids = mesh.FacesIndices().View();
    if (ids.size() != 4 * mesh.FacesCount()) {
        return false;
    }
    for (size_t j = 0; j < ids.size(); j += 4) {
        output << "f " << ids[j] + 1 << " " << ids[j + 1] + 1 << " " << ids[j + 2] + 1 << " "
               << ids[j + 3] + 1 << "\n";
    }
    output.close();
    return bool(output);
}
}

/**
 * @brief Times the public solid API including validation on each call.
 * @param argc Argument count including executable.
 * @param argv Fixture number, sampling triangle count, repetitions, OBJ path and optional preview.
 * @return Zero only for repeatable solid output that passes an independent inspection.
 */
int main(int argc, char** argv) {
    unsigned   id = 0, triangles = 0, rounds = 0;
    const bool reuse = argc == 6 && std::string_view(argv[5]) == "preview";
    if ((argc != 5 && !reuse) || !Read(argv[1], id) || !Read(argv[2], triangles) ||
        !Read(argv[3], rounds) || !triangles || !rounds) {
        return 1;
    }

    /*
     * A fixed fixture and field density isolate scheduling and arithmetic
     * changes from sampling. The preview varies only the acceptance tolerance.
     */
    Test::QuadCases::Geometry fixture(id, 20261219);
    const auto                input = fixture.Build();
    TrisQuad                  converter(input);
    QuadPreview               preview;
    QuadOptions               options;
    options.atlas_triangles_  = triangles;
    options.max_faces_        = 20000;
    options.preserve_sharp_   = false;
    options.max_volume_error_ = .30;
    std::shared_ptr<Soup> first;
    for (unsigned pass = 0; pass < rounds; ++pass) {
        options.max_deviation_ = pass % 2 ? .40 : .45;
        const auto start       = std::chrono::steady_clock::now();
        const bool success =
            reuse ? converter.Convert(options, preview) : converter.Convert(options);
        const double ms =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
                .count();
        const auto  output = converter.GetSoup();
        const auto& report = converter.Report();
        if (!success || !output || !report.watertight_ || !output->IsManifoldSurface(true)) {
            std::cerr << "rejected " << int(report.status_) << " " << report.faces_ << "\n";
            return 2;
        }
        if (!first) {
            first = output;
        } else if (
            !std::ranges::equal(first->Vertices().View(), output->Vertices().View()) ||
            !std::ranges::equal(first->FacesIndices().View(), output->FacesIndices().View())) {
            return 3;
        }
        std::cout << (reuse && pass ? "preview" : "full") << " " << ms << " "
                  << output->VerticesCount() << " " << report.faces_ << " " << report.source_error_
                  << " " << report.result_error_ << " " << report.volume_error_ << "\n";
    }
    return CheckAndWrite(*first, argv[4]) ? 0 : 4;
}
