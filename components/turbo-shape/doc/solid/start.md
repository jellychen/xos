# 从草图到实体，从曲面到网格

[模块目录](README.md) · [文件与内存](guide.md)

第一个示例构造一块带通孔的板，改变厚度并撤销，然后用 STEP 重新打开并检查通孔与短边。第二个示例按指定误差生成球面网格，保留 UV，写入内存并重读。检查角点 UV、顶点位置、三角形顺序，以及写入不支持 UV 的格式时原缓冲区是否保留。

```cpp
#include <solid/solid.h>

#include <string>

bool ExampleSolidPlate() {
    namespace Solid = XOS::TS::Solid;

    Solid::Region plate;
    plate.outer_ = {{0, 0}, {40, 0}, {40, 30}, {0, 30}};
    plate.holes_ = {{{2, 2}, {6, 2}, {6, 8}, {2, 8}}};
    Solid::BodyHistory history;
    if (!history.Commit(Solid::Extrude(plate, 3.))) {
        return false;
    }
    const auto body = history.Current();
    const auto mesh = body.Triangulate();
    std::string bytes;
    if (!Solid::SaveGeometry(body, Solid::GeometryFormat::STEP, bytes)) {
        return false;
    }
    const auto doc = Solid::LoadGeometry(bytes);
    if (!doc || doc.bodies_.size() != 1) {
        return false;
    }
    const auto& part = doc.bodies_.front();
    const auto report = part.Check(Solid::CheckLevel::ALL, 3.5);
    if (!report || report.short_edges_.size() != 8 || !part.IsExtrusion() ||
        part.Profile().holes_.size() != 1 || part.WithHeight(6.).Volume() != 7056.) {
        return false;
    }
    return mesh && mesh.triangles_.size() == 32 && body.Shell().IsClosedManifold() &&
        body.Volume() == 3528. && history.Commit(body.WithHeight(6.)) &&
        history.Current().Volume() == 7056. && history.Undo() &&
        &history.Current().Shell() == &body.Shell();
}

bool ExampleSolidMesh() {
    namespace Solid = XOS::TS::Solid;

    const auto shape = Solid::Sphere(2.);
    const auto model = Solid::TessellateGeometry(shape, .01, true);
    std::string bytes;
    if (!model || !Solid::SaveGeometry(model, Solid::GeometryFormat::OBJ, bytes)) {
        return false;
    }
    const auto before = bytes;
    const auto copy = Solid::LoadGeometry(bytes);
    return copy && copy.mesh_.points_ == model.mesh_.points_ &&
        copy.mesh_.indices_ == model.mesh_.indices_ && copy.mesh_.uv_ == model.mesh_.uv_ &&
        !Solid::SaveGeometry(model, Solid::GeometryFormat::STL, bytes) && bytes == before;
}
```
