# Surface 网格体检与修复

`XOS::TS::Surface::Doctor` 只使用内核里的 Surface、基础数学、并行和三角化。关闭 boolean、bvh、soup、convert 后仍能处理闭壳相交。可用 `--turbo_shape_threads=n` 串行编译。

## 先检查再修复

```cpp
#include <surface/doctor/doctor.h>

using namespace XOS::TS::Surface;

bool RepairForPrint(Mesh& mesh, Doctor::Report& remaining) {
    Doctor::Options options;
    options.minimum_length_ = 1e-6;
    options.stitch_distance_ = 4e-6;
    options.max_hole_edges_ = 128;
    return Doctor::Repair(mesh, options, &remaining);
}
```

长度、弦高和缝合距离均按模型坐标单位解释。面积使用单位的平方。示例适用于最小有效特征远大于该容差的模型。默认长度阈值为包围盒对角线的千万分之一，绝对长度与相对长度取较大值。显式缝合距离为零时，使用有效长度的四倍。默认不限制补洞边数。薄壁、小字、窄槽或相距很远的独立零件应按实际尺度指定容差。

- `IsWatertight(mesh, &openings)` 检查闭合拓扑，列出每条空闲半边。闭合壳仍可能相互穿插。
- `CheckSelfIntersections` 在确认接触后可提前结束。`FindSelfIntersections` 完整返回连通组，每组含去重的原始面 `faces_` 和原始面配对 `pairs_`。同一个大面被不同部位刺穿时可以出现在多个组里。面环自身相交会出现两个相等的面句柄。分组按面邻接关系构造，没有输出精确交线。
- 查询返回 `INCOMPLETE` 时应检查 `unresolved_faces_`。不能根据空的相交列表认定安全。
- `Inspect` 还会标记孤立点、非有限坐标、短边、两边面、面积或有效高度过小的面、方向反转的壳和近零体积壳。只有 `Report::IsClean()` 同时满足闭合、完整扫描、几何和方向检查。
- `Repair` 使用独立 COW 候选，先匹配相反方向的边界及采样密度不同的边链，再处理残余洞。优先沿最长邻边吸收扁平三角形。单壳折入尝试局部顶点调整，必要时只移除可恢复的三角扇。多壳相交通过局部平面分割、射线绕数、共面归属和共用切分点重建外表面。不同闭壳按包含深度交替决定材料和空腔。
- 修复成功后应重新获取句柄。干净网格无写操作。失败返回 `false`，原网格及属性保持不变，`remaining.repair_error_` 指示输入、拓扑、边界、扫描、相交、定向或复检阶段。诊断选择始终指向返回时仍然有效的版本。需要操作历史时，在调用前用 `mesh.MakeSnapshot()` 保存父版本。

## 几何与打印边界

修复优先保留原坐标、未受影响的面和可以对应的属性。新增的切分顶点、边和角可能使用属性默认值。缝合、封口与局部折叠修复会改变局部形体。穿插的独立闭壳按照实体外表面重建，嵌套的空腔按奇偶规则保留。模型本身没有零件用途或显式材料语义，无法自动判断两个相交零件究竟应该合并还是保持分离。

仅点接触、仅边接触、超过局部切分预算、缺乏可靠边界或无法安全表示的几何允许拒绝。浮点检查和压力测试不构成对任意输入的数学证明。壁厚、悬垂、打印机公差和切片工艺需在应用层另外检查。实际打印管线还应检查最终导出的三角形。见 [打印回归](../../../../benchmark/turbo-shape/print-repair-test.cc)。
