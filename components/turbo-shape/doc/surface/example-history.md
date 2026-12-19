# 有数量上限的网格快照

[Surface 目录](README.md) · [History 接口](history.md) · [交互工具的生命周期](operator/example-drag.md) · [回滚验收](../../../../benchmark/turbo-shape/surface-operator-report/direct-edits/history.md)

一个 `Surface::History` 管理一个活动网格。调用者决定哪些状态要保存。构造时可以传入保留的快照数，省略上限表示不主动淘汰。每个编号只代表一个已保存的版本，保留编号不会保留模型。下面演示操作前保存，操作后保存，用两个编号撤销和重做，再缩小上限。

```cpp
#include <surface/embedded/shapes.h>
#include <surface/history.h>
#include <surface/operator/edge/op.h>

using namespace XOS::TS;

/**
 * @brief Checks a bounded history across a topology change, undo, redo and eviction.
 * @return True if the operation and all checkpoint semantics agree.
 */
bool ExampleSurfaceHistory() {
    using namespace Surface;
    auto mesh = Shapes::Hexahedron();
    History history(mesh, 2);
    auto tags = mesh->AddFaceProperty<int>("f:part", 0);
    tags.Set(Face(0), 42);
    const auto before = history.MakeSnapshot();
    if (!EdgeOps::OP(mesh).RingCut(Edge(0), nullptr).IsValid()) {
        return false;
    }

    const auto after = history.MakeSnapshot();
    if (!history.Rollback(before) || mesh->FacesCount() != 6 ||
        mesh->GetFaceProperty<int>("f:part")[Face(0)] != 42) {
        return false;
    }

    mesh->GetFaceProperty<int>("f:part").Set(Face(0), -1);
    if (!history.Rollback(after) || mesh->FacesCount() != 10 ||
        mesh->GetFaceProperty<int>("f:part")[Face(0)] != 42) {
        return false;
    }

    history.SetMaxSnapshots(1);
    if (history.SnapshotCount() != 1 || history.Rollback(before) || !history.Rollback()) {
        return false;
    }

    history.Clear();
    return history.MaxSnapshots() == 1 && !history.Rollback(after);
}
```

- `MakeSnapshot()` 保存当前网格的属性表、坐标、连接、删除标记及关联属性。开始时共享底层存储，首次写入相应页时分离。每次显式保存都会占用一个名额。
- `Rollback(id)` 原地恢复指定版本。`Rollback()` 恢复最近一次保存的版本。回滚不会自动保存当前编辑，也不会删除更新的快照。未保存的改动在恢复后丢弃。编号无效、已淘汰或来自另一个历史时返回 `false`，活动网格不变。
- 达到上限时下一次保存会淘汰最早保存的版本。降低上限当场淘汰超额版本。设为 0 时清空并暂停记录，随后 `MakeSnapshot()` 返回 0。`Clear()` 清空记录并保留上限。
- 上限只计算该历史中的快照数量。活动网格、其他历史和直接通过 `Mesh::MakeSnapshot()` 保存的外部副本可以共享相同的数据页。最后一个持有者释放后，页上的对象才会销毁。自定义属性如果本身是指针，保存的是指针值及其正常的所有权语义，外部对象的内部状态不在快照范围内。
- 同一网格的写入和历史操作应串行执行。恢复后重新获取属性句柄和访问表，结束原有拖动工具。镜像编辑保存控制网格，恢复后根据当前参数重新求值。轴、裁剪参数、外部选择容器和应用界面状态由调用方单独记录。
