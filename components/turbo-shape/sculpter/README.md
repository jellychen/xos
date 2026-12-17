# 雕刻会话

使用 [Session](sculpter.h) 持有一份非空、已通过拓扑检查的 Surface 网格。`--turbo_shape_sculpter=n` 可关闭这个模块。笔刷与预设统一放在 [brushes](brushes/) 下。

```cpp
#include <sculpter/sculpter.h>

using namespace XOS::TS::Sculpter;

Session editor(mesh);
Brush brush(Tool::DRAW, 0.1);
brush.mirror_.x = true;
auto saved = editor.TakeSnapshot();
bool changed = editor.Apply(brush, Sample{{0.2, 0.1, 0.0}});
if (changed) {
    bool restored = editor.Rollback(saved);
}
```

`mesh` 为共享的半边网格。位置、半径、拖动距离和镜像原点均使用模型局部坐标。命中点由调用方提供。没有命中、网格已被外部修改或候选无效时，检查操作返回值。

连续笔画先调用 `BeginStroke`，随后向 `Dab` 传入采样。`Preview` 返回独立 COW 版本。`EndStroke` 把整笔作为一个历史步骤提交，`CancelStroke` 丢弃预览。空闲状态下可调用 `Undo`、`Redo` 或 `Rollback`。默认保留 64 步自动历史，显式快照需由调用方持有。外部算子更换网格版本后应重建会话。

[预设和笔画回归](../../../benchmark/turbo-shape/sculpter-test.cc) 包含对称、密度细分和历史检查。已测的 Blender 笔画与千万面性能范围见[测试记录](../../../benchmark/turbo-shape/README.md)。
