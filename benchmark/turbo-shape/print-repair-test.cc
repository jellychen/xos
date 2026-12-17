/**
 * @file print-repair-test.cc
 * @brief Verifies the actual triangle stream after repair, encoding and reimport.
 */

#include <convert/soup.h>
#include <soup/io/io.h>
#include <surface/doctor/doctor.h>
#include <tris/manifold.h>
#include <tris/repair-3pr.h>
#include <tris/tris-builder.h>

#include <stdexcept>

namespace {

using namespace XOS::TS;

/**
 * @brief Rejects missing geometry or a topology failure even when assertions are disabled.
 * @param ok Required invariant.
 * @param message Failure explanation.
 */
void Check(bool ok, const char* message) {
    if (!ok) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Checks a complete output path through the public solid validator.
 * @param soup Triangulated closed output.
 * @param format Requested export encoding.
 */
void Validate(const Soup& soup, SoupFormat format) {
    std::string bytes;
    Check(SoupIO::Save(soup, format, bytes), "Encoding failed");
    const auto back = SoupIO::Load(bytes, format);
    Check(
        back && back->FacesCount() == soup.FacesCount() && back->IsManifoldSurface(true),
        "Exported mesh has a crack");
    const auto mesh = Convert::SoupConversion::ToMesh(back.get());
    Check(
        mesh && mesh->FacesCount() == back->FacesCount() &&
            Surface::Doctor::Inspect(*mesh).IsClean(),
        "Dirty printable result");
}

}

/**
 * @brief Covers a missing lid, residual line defects, implicit triples and stale output state.
 * @return Zero when every path publishes only verified triangles.
 */
int main() {
    const auto source = SoupIO::Load(
        "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nv 0 0 1\nv 1 0 1\nv 1 1 1\nv 0 1 1\nf 1 4 3 2\nf 1 2 "
        "6 5\nf 2 3 7 6\nf 3 4 8 7\nf 4 1 5 8\n");
    const auto input = Tris::MakeFromSoup(source.get());
    Check(input && !input->IsManifold(true), "Missing lid not detected");
    TrisRepair3dPrinter printer;
    printer.SetTris(input);
    Check(printer.TryRepair(), "Repair failed");
    const auto result = printer.GetResultSoup();
    Check(
        result && result->FacesCount() == 12 && result->IsAllFacesTriangle(),
        "Invalid output triangle count");
    for (auto format :
         {SoupFormat::OBJ,
          SoupFormat::STL,
          SoupFormat::THREE_MF,
          SoupFormat::GLB,
          SoupFormat::AMF}) {
        Validate(*result, format);
    }
    TrisBuilder invalid;
    for (unsigned i = 0; i < 3; ++i) {
        invalid.AddVertex(i, 0, 0);
    }
    invalid.AddVertex(0, 1, 0);
    invalid.AddFace(0, 1, 2);
    invalid.AddFace(0, 1, 3);
    const auto            broken = invalid.Commit();
    std::vector<uint32_t> vertices{77}, faces{88};
    Check(
        !TrisManifold::Repair(*broken, &vertices, &faces) &&
            vertices == std::vector<uint32_t>{77} && faces == std::vector<uint32_t>{88},
        "Repair discarded an uncovered segment");
    printer.SetTris(broken);
    Check(
        !printer.GetResultSoup() && !printer.TryRepair() && !printer.GetResultSoup(),
        "Stale output after failure");
    TrisBuilder implicit;
    implicit.AddVertex(0, 0, 0);
    implicit.AddVertex(1, 0, 0);
    implicit.AddVertex(0, 1, 0);
    const auto sheet = implicit.Commit();
    Check(sheet->IsManifold() && !sheet->IsManifold(true), "Implicit connectivity failed");
    return 0;
}
