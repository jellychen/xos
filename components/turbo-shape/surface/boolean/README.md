# 有序布尔与孔口选区

[BooleanGenerator](boolean-generator.h) 可在同一坐标系内连续处理多个实体。构建时启用 `turbo_shape_boolean` 和 `turbo_shape_surface`，关闭修改器栈也能使用。仍可独立使用[二元布尔](../../boolean/csg.h)。

```cpp
#include <surface/boolean/boolean-generator.h>
#include <surface/operator/face/weighted-subdivision.h>

using namespace XOS::TS::Surface;

BooleanGenerator holes;
holes.Append(first, XOS::TS::Boolean::A_NOT_B);
holes.Append(second);
BooleanMap selection;
auto original = plate->MakeSnapshot();
auto cage = holes.PreviewCage(*plate, &selection);
if (cage && !selection.seams_.empty() &&
    FaceOps::WeightedSubdivision::SetSharpness(*cage, selection.seams_, 2)) {
    auto preview = FaceOps::WeightedSubdivision::Preview(*cage, {.require_closed_ = true});
    if (preview) {
        *plate = *preview;
    }
}
```

示例中的三个输入是 `std::shared_ptr<Mesh>`。可用 `*plate = *original` 回到控制网格。只提交多边形布尔结果时，在控制网格上调用 `holes.Apply(*plate, &selection)`。它会在成功后清空表达式。上例的折痕和细分只作用于独立分支。

- **顺序与版本**　从控制网格开始，逐项做并、交、差、反向差或异或。默认从当前实体中减去新输入。位置从零开始，支持 `Insert`、`Replace`、`SetOperation`、`SetEnabled`、`Move`、`Remove` 和 `Clear`。生成器持有共享输入，坐标和属性写入都会触发重新检查。已验证的前缀按 COW 版本缓存，`Recomputed()` 返回最近一次实际执行的项数。大网格长序列会保留各步结果，结束编辑后用 `Clear()` 释放。若在外层修改器栈中引用生成器，外部刀具改变后调用外层的 `Invalidate(index)`。
- **轮廓构造**　`Preview` 保留多边面。裁切时先为接近共线、转成单精度后容易出现薄片的角点选择可见内弦，再沿轮廓逐边配对。每条边只接受两个反向半边，每个焊接点只允许一个闭合扇区。落在面内部的相切点也参加约束。`PreviewCage` 另为凹面补连线，改善极薄三角形并合并能保持凸性的相邻片。
- **返回语义**　两个预览接口都返回独立快照。空集返回零面网格。不能表示为一个合法边界时返回空指针，`Apply` 返回 `false`，输入、映射和表达式保持原状。例如外部点接触或棱接触的并集，以及相交实体的交错异或。
- **分件编辑**　需要保留这些接触时用 [ComputeParts](../../boolean/csg.h)。成功得到零个、一个或两个独立结果。两个结果可在空间相切，必须分别编辑、导出，不能再次焊成同一张网格。内腔尖点贴到外壁时，减法仍可能无法表达为合法实体，此时保留原输出并返回 `false`。分件接口只处理二元几何，不传递生成器的选区映射。
- **选区与来源**　[BooleanMap](boolean-map.h) 的 `faces_[f.Index()]` 保存原输入编号、原面的物理槽位和相对翻转标记。控制网格编号为 0，其他输入为当前项位置加 1，含停用位置。忽略已删除槽位。`seams_` 包含两侧来自不同输入的边，也会包含跨输入的共面接缝。同源补边不进入该集合。后续切割可把一条边分成多段，按当前映射选择完整边环。重排、压实或编辑拓扑后重新取映射。
- **属性**　原面字段随片段继承，保留点、原角和原边的子段复制相应属性。新元素的未知字段取列默认值，同名异型不能合并。支持 `v:tex`、`h:tex`、`v:topo:uv`、`h:topo:uv` 和具名 `v:uv:*`、`h:uv:*`。新角点沿各自所属面做重心插值。仅有顶点 UV 时补角点层，接缝两侧可独立采样。重建已存在的面和顶点法线。布尔后的新倒角面和细分子面仍由各自算子管理。

[回归用例](../../../../benchmark/turbo-shape/boolean-generator-test.cc) 覆盖打孔、孔口倒角或倒圆、折痕细分、嵌套腔、近共面楔形、射线擦顶点、删除槽位、属性和回滚。

[严格实体回归](../../../../benchmark/turbo-shape/boolean-generator-stress.cc)还验证切割球体后由浮点舍入引起的薄三角形。仅当接触区域内存在拓扑相邻的面时，尝试在原面内部替换造成问题的对角线。保留边界、顶点坐标和原面来源，每次补线后重新检查全体。无法稳定分解或仍有接触则拒绝提交。异或的两个部分可能沿交线接触，几何严格模式下这种结果同样拒绝。

### 重复预览

同一组输入和顺序再次调用 `PreviewCage` 时，复用上一份通过检查的控制笼和完整来源映射，返回新的 COW 快照。首次未请求映射时，后续仍能读取。修改输入属性、几何、启用状态或排列都会触发失效。测试分别计量新建、末项变化和命中缓存的预览，见[复测数据](../../../../benchmark/turbo-shape/boolean-edit-timings.csv)。
