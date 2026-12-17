/**
 * @file soup-io-test.cc
 * @brief Verifies file and memory geometry, interoperability, corruption handling and precision.
 */

#include <soup/io/io.h>
#include <soup/soup.h>

#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <numbers>
#include <stdexcept>

namespace {

using namespace XOS::TS;

/**
 * @brief Keeps release test failures visible.
 * @param valid Required invariant.
 * @param message Explanation on failure.
 * @throws std::runtime_error If a file or model did not meet its contract.
 */
void Check(bool valid, const std::string& message) {
    if (!valid) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Computes signed volume without invoking the export triangulator.
 * @param mesh Closed polygon surface.
 * @return Volume in cubic model units.
 */
double Volume(const Soup& mesh) {
    double volume = 0;
    size_t offset = 0;
    for (auto size : mesh.FacesVerticesCount().View()) {
        const auto point = [&](size_t i) {
            return glm::dvec3(mesh.GetPosition(mesh.FacesIndices()[offset + i]));
        };
        for (size_t j = 2; j < size; ++j) {
            volume += glm::dot(point(0), glm::cross(point(j - 1), point(j)));
        }
        offset += size;
    }
    return volume / 6;
}

/**
 * @brief Loads a human-authored cube with negative OBJ indices and six quadrilaterals.
 * @return Closed outward solid.
 */
std::shared_ptr<Soup> Cube() {
    constexpr auto kModel = R"(# simple
v 0 0 0
v 1 0 0
v 1 1 0
v 0 1 0
v 0 0 1
v 1 0 1
v 1 1 1
v 0 1 1
f 1 4 3 2
f 1 2 6 5
f 2 3 7 6
f 3 4 8 7
f 4 1 5 8
f -4 -3 -2 -1
)";
    auto           cube   = SoupIO::Load(kModel);
    Check(cube && cube->IsManifoldSurface(true) && Volume(*cube) == 1, "Source cube invalid");
    return cube;
}

/**
 * @brief Exercises every writable format and ensures failed writes preserve existing bytes.
 * @param folder Test-owned directory.
 */
void RoundTrips(const std::filesystem::path& folder) {
    const auto                                   cube       = Cube();
    constexpr std::pair<SoupFormat, const char*> kFormats[] = {
        {      SoupFormat::OBJ,  "cube.obj"},
        {      SoupFormat::PLY,  "cube.ply"},
        {      SoupFormat::OFF,  "cube.off"},
        {      SoupFormat::STL,  "cube.STL"},
        {SoupFormat::STL_ASCII,  "text.stl"},
        {      SoupFormat::GLB,  "cube.glb"},
        {     SoupFormat::GLTF, "cube.gltf"},
        { SoupFormat::THREE_MF,  "cube.3mf"},
        {      SoupFormat::AMF,  "cube.amf"},
        {     SoupFormat::VRML,  "cube.wrl"},
        {      SoupFormat::X3D,  "cube.x3d"},
        {      SoupFormat::VTK,  "cube.vtk"}
    };
    for (const auto& [type, name] : kFormats) {
        std::string bytes, error;
        Check(SoupIO::Save(*cube, type, bytes, &error), name);
        const auto verify = [&](const auto& mesh) {
            const size_t faces = type == SoupFormat::PLY || type == SoupFormat::OFF ||
                                         type == SoupFormat::OBJ || type == SoupFormat::VRML ||
                                         type == SoupFormat::X3D || type == SoupFormat::VTK
                                     ? 6
                                     : 12;
            Check(
                mesh && mesh->FacesCount() == faces && mesh->VerticesCount() == 8 &&
                    mesh->IsManifoldSurface(true) && Volume(*mesh) == 1,
                std::string(name) + " " + error);
        };
        verify(SoupIO::Load(bytes, SoupFormat::AUTO, {}, &error));
        const auto view =
            std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
        verify(SoupIO::Load(view, type, {}, &error));
        const auto file = folder / name;
        Check(SoupIO::SaveFile(*cube, file, type, &error), name);
        verify(SoupIO::LoadFile(file, {}, &error));
        Check(!SoupIO::Load(bytes, type, {.max_bytes_ = bytes.size() - 1}), "Byte budget ignored");
        Check(!SoupIO::Load(bytes, type, {.max_elements_ = 6}), "Geometry budget ignored");
        Check(!SoupIO::SaveFile(Soup{}, file, type), "Invalid overwrite");
        verify(SoupIO::LoadFile(file));
        if (type == SoupFormat::STL || type == SoupFormat::GLB || type == SoupFormat::THREE_MF ||
            type == SoupFormat::PLY) {
            for (size_t n = 0; n < bytes.size(); n += 7) {
                Check(
                    !SoupIO::Load(std::string_view(bytes).substr(0, n), type),
                    "Truncated binary model accepted");
            }
        }
        if (type == SoupFormat::THREE_MF) {
            bytes[bytes.find("<model") + 2] ^= 1;
            Check(!SoupIO::Load(bytes, type), "Damaged ZIP CRC accepted");
        }
        if (type == SoupFormat::STL) {
            bytes.replace(0, 5, "solid");
            verify(SoupIO::Load(bytes));
        }
    }
    std::string unchanged = "keep";
    Check(
        !SoupIO::Save(*cube, SoupFormat::STEP, unchanged) && unchanged == "keep",
        "Missing writer changed buffer");
    Check(
        cube->SaveFile(folder / "compat.srl") && !cube->SaveFile(folder / "unsupported.blend"),
        "File extension dispatch");
}

/**
 * @brief Tests packed and nonpacked text fields independently of the writer.
 */
void TextCases() {
    const auto obj = SoupIO::Load(
        "v 0 0 0\nv 1 0 0\nv 0 1 0\nvt .2 .3\nvt 1 0\nvt 0 1\nvn 0 0 1\nf -3/1/1 -2/2/1 -1/3/1\nl "
        "1 2 3\n");
    Check(
        obj && obj->HasVerticesNormal() && obj->HasFacesVerticesUV() &&
            obj->LooseEdgesIndices().Count() == 4,
        "OBJ attribute loss");
    std::string memory;
    Check(SoupIO::Save(*obj, SoupFormat::OBJ, memory), "OBJ encoding failed");
    const auto back = SoupIO::Load(memory);
    Check(
        back && back->FacesVerticesUv()[0].x == .2f && back->VerticesNormal()[2].z == 1 &&
            back->LooseEdgesIndices()[3] == 2,
        "OBJ round trip");
    const auto ply = SoupIO::Load(
        "ply\nformat ascii 1.0\nelement vertex 3\nproperty double z\nproperty float x\nproperty "
        "float y\nelement face 1\nproperty list uchar int vertex_indices\nend_header\n0 0 0\n0 1 "
        "0\n0 0 1\n3 0 1 2\n");
    Check(ply && ply->GetPosition(1) == glm::vec3(1, 0, 0), "PLY property order");
    for (auto invalid :
         {"v 0 0 0\nf -2 -1 -1",
          "v nan 2 3\nl 1 2",
          "OFF\n3 1 0\n0 0 0\n",
          "solid x\nfacet normal 0 0 1",
          "{\"asset\":{}}",
          "<amf><object id=\"1\">",
          "garbage"}) {
        Check(!SoupIO::Load(invalid), "Invalid input accepted");
    }
}

/**
 * @brief Checks tighter tolerances against analytic cylinder and sphere volumes.
 */
void Precision() {
    const std::string prefix =
        "ISO-10303-21;\nHEADER;\nENDSEC;\nDATA;\n#1=CARTESIAN_POINT('',(0.,0.,0.));\n#2=DIRECTION('"
        "',(0.,0.,1.));\n#3=AXIS1_PLACEMENT('',#1,#2);\n";
    const std::string suffix = "ENDSEC;\nEND-ISO-10303-21;\n";
    for (bool sphere : {false, true}) {
        const auto file =
            prefix +
            (sphere ? "#4=SPHERE('',2.,#1);" : "#4=RIGHT_CIRCULAR_CYLINDER('',#3,3.,2.);") + suffix;
        std::string error;
        const auto  coarse = SoupIO::Load(
            file, SoupFormat::STEP, {.chord_tolerance_ = .2, .angular_tolerance_ = 1}, &error);
        Check(coarse && coarse->IsManifoldSurface(true), "STEP coarse " + error);
        const auto fine = SoupIO::Load(
            file, SoupFormat::AUTO, {.chord_tolerance_ = .001, .angular_tolerance_ = 1}, &error);
        Check(
            fine && fine->IsManifoldSurface(true) && fine->FacesCount() > coarse->FacesCount(),
            "STEP fine " + error);
        const auto exact = std::numbers::pi * (sphere ? 32. / 3. : 12.);
        Check(
            std::abs(Volume(*fine) - exact) < .001 * exact &&
                std::abs(Volume(*fine) - exact) < std::abs(Volume(*coarse) - exact),
            "STEP error did not decrease");
        Check(
            !SoupIO::Load(file, SoupFormat::STEP, {.max_segments_ = 3}),
            "STEP subdivision limit ignored");
    }
    const auto poly = prefix +
                      "#4=CARTESIAN_POINT('',(1.,0.,0.));#5=CARTESIAN_POINT('',(0.,1.,0.));#6=POLY_"
                      "LOOP('',(#1,#4,#5));#7=FACE_OUTER_BOUND('',#6,.T.);#8=FACE('',(#7));" +
                      suffix;
    Check(SoupIO::Load(poly) && SoupIO::Load(poly)->FacesCount() == 1, "STEP poly loop");
    Check(
        !SoupIO::Load(
            prefix + "#4=B_SPLINE_SURFACE('',0);#5=ADVANCED_FACE('',(),#4,.T.);" + suffix),
        "Unsupported surface was silently ignored");
}

}

/**
 * @brief Runs independent geometry checks and optional external fixture validation.
 * @param argc Argument count.
 * @param argv Optional local output directory followed by external unit cube fixture paths.
 * @return Zero when all checks pass.
 */
int main(int argc, char** argv) {
    const auto directory =
        argc > 1
            ? std::filesystem::path(argv[1])
            : std::filesystem::temp_directory_path() /
                  ("ts-io-" +
                   std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    RoundTrips(directory);
    TextCases();
    Precision();
    for (int i = 2; i < argc; ++i) {
        std::string error;
        const auto  mesh = SoupIO::LoadFile(argv[i], {}, &error);
        Check(
            mesh && mesh->IsManifoldSurface(true) && std::abs(Volume(*mesh) - 1.) < 1e-6,
            std::string(argv[i]) + " " + error);
    }
    if (argc == 1) {
        std::filesystem::remove_all(directory);
    }
    return 0;
}
