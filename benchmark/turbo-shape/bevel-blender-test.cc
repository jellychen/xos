/**
 * @file bevel-blender-test.cc
 * @brief Oriented prism bevels with profile, rail, material and snapshot comparisons.
 */

#include <surface/doctor/doctor.h>
#include <surface/embedded/shapes.h>
#include <surface/operator/chamfer/e/op.h>
#include <surface/operator/chamfer/e/oriented-patch.h>
#include <surface/operator/chamfer/round-shapes/shape.h>

#include <array>
#include <iomanip>
#include <iostream>
#include <limits>
#include <string_view>

namespace {
using namespace XOS::TS::Surface;
using namespace Chamfer::E;

/**
 * @brief Streams oriented face loops in compact indexing without modifying the result.
 * @param mesh Generated bevel with a material slot on every output face.
 */
void Export(const Mesh& mesh) {
    std::vector<size_t> slots(mesh.VerticesSize());
    size_t              next = 0;
    std::cout << mesh.VerticesCount();
    for (auto v : mesh.Vertices()) {
        slots[v.Index()] = next++;
        const auto& p    = mesh.GetPosition(v);
        std::cout << ' ' << p[0] << ' ' << p[1] << ' ' << p[2];
    }
    const auto materials = mesh.GetFaceProperty<unsigned>("f:material");
    std::cout << ' ' << mesh.FacesCount();
    for (auto f : mesh.Faces()) {
        std::cout << ' ' << materials[f] << ' ' << mesh.Valence(f);
        for (auto v : mesh.Vertices(f)) {
            std::cout << ' ' << slots[v.Index()];
        }
    }
    std::cout << '\n';
}

/**
 * @brief Reconstructs each input independently of the captured Blender result.
 * @return Nonzero for malformed input, illegal geometry or changed input snapshots.
 */
int Compare() {
    unsigned mode, segments, nv, nf, a, b;
    float    profile, amount;
    std::cout << std::setprecision(10);
    while (std::cin >> mode >> segments >> profile >> amount >> nv >> nf >> a >> b) {
        Mesh mesh;
        for (unsigned i = 0; i < nv; ++i) {
            float x, y, z;
            if (!(std::cin >> x >> y >> z)) {
                return 1;
            }
            mesh.AddVertex(x, y, z);
        }
        for (unsigned i = 0; i < nf; ++i) {
            unsigned count;
            if (!(std::cin >> count)) {
                return 1;
            }
            std::vector<Vertex> ring;
            for (unsigned j = 0; j < count; ++j) {
                unsigned id;
                if (!(std::cin >> id) || id >= nv) {
                    return 1;
                }
                ring.emplace_back(id);
            }
            if (!mesh.AddFace(ring).IsValid()) {
                return 1;
            }
        }
        const auto before = mesh.MakeSnapshot();
        auto       style  = BevelOptions::Blender(amount, segments, profile);
        style.measure_    = static_cast<BevelMeasure>(mode);
        style.material_   = 3;
        const std::array edges{mesh.GetEdge(mesh.FindHalfedge(Vertex(a), Vertex(b)))};
        auto             out = BevelEdges(&mesh, edges, &style);
        if (!mesh.SharesStateWith(*before) || (out && !Doctor::Inspect(*out).IsClean())) {
            return 2;
        }
        if (!out) {
            std::cout << "0\n";
        } else {
            Export(*out);
        }
    }
    return 0;
}

/**
 * @brief Models a client extension that can round one edge but has no serialization tag.
 */
class UntaggedRound final : public Chamfer::RoundShapes::Shape {
public:

    /**
     * @brief Creates the first rail pair, retaining the requested width for later changes.
     * @param offset Perpendicular distance in object units.
     * @return True on construction of the complete strip.
     */
    bool Bevel(float offset) override {
        return Replace(offset, 1);
    }

    /**
     * @brief Replaces the strip on the original straight edge.
     * @param segmentsCount Requested circular intervals.
     * @return True for an accepted preview.
     */
    bool FilletRoundCorner(size_t segmentsCount) override {
        return Replace(width_, segmentsCount);
    }

    /**
     * @brief Gives access to the last accepted mesh.
     * @return The current editable preview.
     */
    std::shared_ptr<Mesh> GetMesh() const override {
        return live_;
    }

private:

    /**
     * @brief Applies a fresh circular section without losing the last valid preview.
     * @param width Object-space offset.
     * @param count Number of subdivisions.
     * @return True if all profile constraints can be met.
     */
    bool Replace(float width, size_t count) {
        const auto       style = BevelOptions::Blender(width, count);
        const std::array selected{Edge(0)};
        auto             preview = BevelEdges(source_.get(), selected, &style);
        if (!preview) {
            return false;
        }
        live_  = std::move(preview);
        width_ = width;
        return true;
    }

    /**
     * @brief Original shape, retained preview and last accepted offset.
     */
    std::shared_ptr<Mesh> source_ = Shapes::Hexahedron();
    std::shared_ptr<Mesh> live_   = source_;
    float                 width_  = 0;
};

/**
 * @brief Verifies that an untagged extension can model but cannot silently claim a built-in tag.
 * @return True if invalid parameters and metadata errors preserve all accepted geometry.
 */
bool CheckExtension() {
    const std::shared_ptr<Chamfer::RoundShapes::Shape> client = std::make_shared<UntaggedRound>();
    if (!client->Bevel(.1f) || !client->FilletRoundCorner(8)) {
        return false;
    }
    const auto saved = client->GetMesh()->MakeSnapshot();
    if (client->FilletRoundCorner(129) || client->Bevel(-1)) {
        return false;
    }
    try {
        (void)client->GetTag();
    } catch (const std::runtime_error&) {
        return saved->SharesStateWith(*client->GetMesh()) && saved->FacesCount() == 14 &&
               Doctor::Inspect(*saved).IsClean();
    }
    return false;
}

/**
 * @brief Exercises conflicting side demands, repeated corners and wrong profile domains.
 * @return True when all inadmissible requests leave the original input untouched.
 */
bool CheckInvalidInputs() {
    const auto       source = Shapes::Hexahedron();
    const auto       saved  = source->MakeSnapshot();
    const std::array selected{Edge(0)};
    for (float p : {-1.f, 1.25f, std::numeric_limits<float>::quiet_NaN()}) {
        const auto style = BevelOptions::Blender(.1f, 4, p);
        if (BevelEdges(source.get(), selected, &style)) {
            return false;
        }
    }
    const std::array<glm::vec2, 2> samples{
        {{0, 1}, {1, 0}}
    };
    auto style            = BevelOptions::Blender(.1f, 4);
    style.custom_profile_ = samples;
    if (BevelEdges(source.get(), selected, &style)) {
        return false;
    }
    style.custom_profile_ = {};
    style.measure_        = static_cast<BevelMeasure>(99);
    if (BevelEdges(source.get(), selected, &style) || !source->SharesStateWith(*saved)) {
        return false;
    }

    Mesh       sheet;
    const auto a = sheet.AddVertex(Point(0, 0, 0));
    const auto b = sheet.AddVertex(Point(1, 0, 0));
    const auto c = sheet.AddVertex(Point(1, 1, 0));
    const auto d = sheet.AddVertex(Point(0, 1, 0));
    using Chamfer::E::Detail::AttachPatchFace;
    if (!AttachPatchFace(&sheet, {a, b, c}).IsValid() ||
        !AttachPatchFace(&sheet, {a, d, c}).IsValid()) {
        return false;
    }
    const auto before = sheet.MakeSnapshot();
    return !AttachPatchFace(&sheet, {a, b}).IsValid() &&
           !AttachPatchFace(&sheet, {a, b, d, b}).IsValid() &&
           !AttachPatchFace(&sheet, {a, b, c}).IsValid() &&
           !AttachPatchFace(&sheet, {a, b, Vertex()}).IsValid() && sheet.SharesStateWith(*before) &&
           Doctor::Inspect(sheet).IsCleanSurface();
}

}

/**
 * @brief Exercises monotone custom sections, rail flags and invalid parameter isolation.
 * @param argc Number of arguments.
 * @param argv Pass --blender to enable reference streaming.
 * @return Zero after all requested cases pass.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--blender") {
        return Compare();
    }
    if (!CheckExtension() || !CheckInvalidInputs()) {
        std::cerr << "Invalid bevel extension or patch admission" << '\n';
        return 5;
    }
    const auto       source = Shapes::Hexahedron();
    const auto       saved  = source->MakeSnapshot();
    const std::array edges{Edge(0)};
    for (unsigned measure = 0; measure < 5; ++measure) {
        for (float p : {0.f, .125f, .25f, .35f, .5f, .625f, .75f, 1.f}) {
            for (unsigned n : {1u, 2u, 3u, 4u, 5u, 8u, 16u, 32u}) {
                auto style       = BevelOptions::Blender(measure == 3 ? 10.f : .1f, n, p);
                style.measure_   = static_cast<BevelMeasure>(measure);
                style.mark_seam_ = style.mark_sharp_ = true;
                style.material_                      = 3;
                auto out                             = BevelEdges(source.get(), edges, &style);
                if (!out || !Doctor::Inspect(*out).IsClean() || !source->SharesStateWith(*saved)) {
                    std::cerr << "Invalid bevel " << measure << ' ' << n << ' ' << p << '\n';
                    return 1;
                }
                auto     features  = out->GetEdgeProperty<bool>("e:feature");
                auto     seams     = out->GetEdgeProperty<bool>("e:seam");
                auto     materials = out->GetFaceProperty<unsigned>("f:material");
                unsigned marked = 0, strip = 0;
                for (auto e : out->Edges()) {
                    marked += features[e] && seams[e];
                }
                for (auto f : out->Faces()) {
                    strip += materials[f] == 3;
                }
                if (marked != 2 || strip != n) {
                    std::cerr << "Incorrect layers " << marked << ' ' << strip << ' ' << n << '\n';
                    return 2;
                }
            }
        }
    }
    std::array<glm::vec2, 4> custom{
        {{0, 1}, {.2f, .9f}, {.9f, .2f}, {1, 0}}
    };
    auto style            = BevelOptions::Blender(.1f, 3);
    style.custom_profile_ = custom;
    auto out              = BevelEdges(source.get(), edges, &style);
    if (!out || !Doctor::Inspect(*out).IsClean()) {
        return 3;
    }
    custom[1].x = 1;
    if (BevelEdges(source.get(), edges, &style) || !source->SharesStateWith(*saved)) {
        return 4;
    }
    return 0;
}
