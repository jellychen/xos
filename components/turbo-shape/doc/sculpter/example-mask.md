# 射线拾取、反向对称雕刻与遮罩历史

[雕刻会话](guide.md) · [空间索引](vertex-tree.md) · [遮罩模式](mask-mode.md)

所有坐标都在模型局部空间中。下面的例子从球顶向下拾取，将法线传给笔刷并在遮罩内反向雕刻。清空自动历史后，显式快照仍能恢复带遮罩的状态。

```cpp
#include <sculpter/sculpter.h>
#include <surface/embedded/shapes.h>

using namespace XOS::TS;

/**
 * @brief Picks the visible surface and restores a masked branch after trimming history.
 * @return True if the mask, mode and mesh can be restored together.
 */
bool ExampleMaskedSculpt() {
    using namespace Sculpter;

    auto mesh = Surface::Shapes::QuadSphere(3);
    Session editor(mesh, 8);
    const auto hit = editor.Raycast({0, 0, 3}, {0, 0, -1});
    if (!hit || !mesh->Available(hit->face_) || hit->distance_ <= 0) {
        return false;
    }
    const Sample sample{hit->point_, hit->normal_};
    Brush mask(Tool::MASK, .6);
    mask.mirror_ = {true, true, false};
    if (!editor.Apply(mask, sample) || !editor.SetMaskMode(MaskMode::INSIDE)) {
        return false;
    }

    const auto painted = editor.TakeSnapshot();
    Brush draw(Tool::DRAW, .45);
    draw.mirror_ = mask.mirror_;
    draw.invert_ = true;
    draw.strength_ = .05;
    draw.dynamic_topology_ = true;
    draw.detail_ = .16;
    if (!editor.Apply(draw, sample) || !editor.Undo() || !editor.Redo() ||
        !editor.SetMaskMode(MaskMode::DISABLED) || !editor.ClearMask()) {
        return false;
    }
    editor.SetHistoryLimit(0);
    return editor.HistoryLimit() == 0 && !editor.UndoCount() && !editor.RedoCount() &&
           editor.Rollback(painted) && editor.GetMaskMode() == MaskMode::INSIDE &&
           mesh->HasVertexProperty("v:sculpt:mask");
}
```

手动快照保留当时的几何、属性、遮罩模式和索引。自动历史缩容不释放调用者仍持有的手动快照。恢复拓扑后重新拾取面句柄，并重新获取属性视图。
