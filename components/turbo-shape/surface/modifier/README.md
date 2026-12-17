# Surface 修改器栈

[ModifierStack](modifier-stack.h) 按顺序在 COW 快照上求值，回调接收可修改的候选网格。返回 `false` 会终止本次求值。使用 `--turbo_shape_modifier=n` 可在构建时关闭修改器栈，其他 Surface 算子仍可使用。

```cpp
#include <surface/modifier/modifier-stack.h>
#include <surface/operator/deformation/op.h>

using namespace XOS::TS::Surface;

ModifierStack stack(true);
stack.Append([](auto& work) { return DeformationOps::OP(work).MirrorX(); });
auto original = mesh->MakeSnapshot();
auto preview = stack.Preview(*mesh);
if (preview && stack.Apply(*mesh)) {
    auto committed = mesh->MakeSnapshot();
    *mesh = *original;
    *mesh = *committed;
}
```

示例中的 `mesh` 是 `std::shared_ptr<Mesh>`。传入 `true` 要求输入和每个中间结果均为非空闭合流形。默认允许具有简单边界的曲面。桥接从开放边界开始，可以使用默认栈，同时把 [BridgeOptions](../operator/edge/bridge-options.h) 的 `require_closed_` 设为 `true` 约束桥接后的结果。

- `Append` 返回从零开始的位置。`Insert`、`Replace`、`Remove`、`Move`、`MoveUp` 和 `MoveDown` 都按当前位置操作。删除和重排后位置会变化。`Move(from, to)` 中的 `to` 是移动后的最终位置。
- `SetEnabled` 和 `IsEnabled` 管理单项开关。`Count` 包含停用项。`IsEmpty` 和 `Clear` 用于检查和清空栈。
- 插入、替换、移动和开关会清掉受影响的后缀缓存。源网格属性或几何发生变化时会重新求值。回调优先按值捕获参数。借用的外部数据变化时由调用者执行 `Invalidate(first)`。
- `Preview` 返回可独立修改的版本，输入和每一级改变的几何都会做拓扑与全局相交检查。只改属性的操作可复用已验证几何。`Apply` 可复用已检查的中间结果，成功后一次性发布并清空栈。失败保留原网格和栈配置。回调抛出的异常向调用方传播。
- 使用单一拥有线程，回调只改传入的工作版本。回调在外部产生的副作用无法自动回滚。需要保留可编辑历史时，在应用前复制栈并保存网格快照。替换活动版本后重新取得属性句柄。

[顺序、失效和回滚测试](../../../../benchmark/turbo-shape/modifier-stack-test.cc) 与 [几何相交测试](../../../../benchmark/turbo-shape/surface-intersections-test.cc) 分别验证预览和提交。
