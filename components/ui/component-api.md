# 组件开发接口与事件

## 用 C++ 或 XML 声明界面

两种写法都生成 `LayoutNode`，再由 `BuildLayout` 构建组件树。以下程序点击按钮后会更新同一个窗口里的文字。

```cpp
#include <ui/ui.h>
#include <ui/view/controller/basic/label.h>

namespace UI = XOS::UI::Builder;

int main() {
    UI::Window window("示例", 360, 180);
    window.Content(UI::Column().Padding(20).Gap(12).Children(
        UI::Text("准备好了").Id("status").Height(28),
        UI::Button("预览").Height(40).Primary().OnClick("preview")
    ));
    return window.Action("preview", [](XOS::UI::ViewEvent& event) {
        if (auto status = UI::Find<XOS::UI::Label>(event, "status")) {
            status->SetText("正在预览");
        }
    }).Show();
}
```

将 `window.Content(...)` 替换为 `window.File("preview.xml")` 即可加载下面的文件。保留相同的 `Action` 和 `Show`。相对资源路径默认从 XML 文件所在目录解析。

```xml
<Column padding="20" gap="12">
  <Text id="status" text="准备好了" height="28"/>
  <Button text="预览" height="40" button-color="#2563eb"
          text-color="#ffffff" on-click="preview"/>
</Column>
```

- `UI::View("标签名")` 适用于当前工厂注册的所有标签。`.Attr("名称", 值)` 与同名 XML 属性使用相同的校验。`.Primary()` 写入上例的按钮色和文字色。`UI::Fill` 对应 `100%`，`UI::Auto` 对应 `auto`。
- `.On("click", "preview")` 和 `.OnClick("preview")` 对应 `on-click="preview"`。C++ 还可以直接传入回调。XML 用名字引用应用注册的动作，或通过 `LayoutOptions::on_event_` 分发。缺少动作且没有分发器时，构建失败。控制器用 `.Controller("名字")` 或 `bind-controller` 接入。列表、树和按钮可直接[绑定共享数据与命令](#共享数据选择命令与拖放)。
- `.Show()` 启动单窗口事件循环。有现成的 `Application` 时调用 `.Open(app, error)`。嵌入其他界面或做离屏测试时调用 `.Build(error)`。用 `.Options(options)` 设置主题、资源目录和工厂。借用的对象应在每次构建期间保持有效。

### 重复使用布局

`window.Xml(xml)` 在设置时解析一次，后续调用 `Build` 会复用声明。`window.File(path)` 每次构建都会重新读取文件。列表项或复用的弹窗也能单独保存模板。

```cpp
using namespace XOS::UI;
std::string error;
auto row = ParseLayoutXml("<Input placeholder='名称'/>", error);
if (!row) return;
auto first = BuildLayout(*row, {}, error);
if (!first) return;
auto second = BuildLayout(*row, {}, error);
if (!second) return;
```

解析只检查 XML 语法和解析限制。组件、属性、主题、重复 ID 和绑定在构建时校验。每次构建创建独立的控件和输入状态。应用回调捕获的外部对象仍由应用管理。

### 动画与生命周期

对已经由 `std::shared_ptr` 管理的组件，可以直接调用 `panel->FadeIn(180)`、`panel->MoveTo(32, 8)` 和 `panel->ScaleTo(1.1f)`。多个属性一起变化时可以共用一个句柄。

```cpp
auto motion = panel->Animate().X(60).Opacity(.6f).Ease("out")
    .OnState([](XOS::UI::AnimationState state) {
        // RUNNING、PAUSED、COMPLETED 或 CANCELLED
    })
    .Play(200);

// 以下操作按交互需要分别调用
motion.Pause();
motion.Resume();
motion.Stop();
```

`OnState` 注册时立即报告当前状态。延迟期间属于 `RUNNING`。调用 `Stop()` 保留当前画面并通知取消，调用 `Complete()` 应用终值并触发完成回调。调用 `panel->StopAnimations()` 可以终止该组件的全部轨道和帧循环。组件从树上移除、组件或祖先隐藏、页面退出展示、窗口关闭时，相关动画自动取消。重新显示不会重放旧动画。时间轴移除单个目标后可以继续驱动其他目标。透明度为零仍可用于淡入。

下列 XML 与 `panel->Animate("x(60) opacity(0.6) duration(200) ease(out)")` 使用同一个解析器。事件通过布局的 `on_event_` 接收，值为 `running`、`paused`、`completed` 或 `cancelled`。

```xml
<Column animate="x(60) opacity(0.6) duration(200) ease(out)" on-animation-state="watch"/>
```

### 填充、描边和蒙版

四个圆角的顺序是左上、右上、右下、左下。直接调用 `SetCornerRadii({24, 8, 16, 0})`，使用构建器 `.Radius(24, 8, 16, 0)` 或 XML `corner-radii="24 8 16 0"` 都可以。

将 `Paint` 放在组件的第一个子节点位置，后面可接普通子节点。若工厂注册了名为 `Paint` 的组件，优先按组件处理。C++ 用 `UI::View("Paint").Children(...)` 构造相同的层级，可参考[逐像素对照测试](../../benchmark/ui/tests/layout-parity.cc)。

```xml
<View height="96" corner-radius="12">
  <Paint>
    <Fill color="#111827"/>
    <Fill kind="linear" from="0 0" to="100% 0" opacity="0.8">
      <Stop offset="0" color="#2563eb"/>
      <Stop offset="1" color="#38bdf8"/>
    </Fill>
    <Stroke width="2" align="inside" color="#ffffff" dashes="6 4"/>
    <Mask kind="linear" from="0 0" to="0 1">
      <Stop offset="0" color="#ffffff"/>
      <Stop offset="1" color="#80ffffff"/>
    </Mask>
  </Paint>
</View>
```

- `Fill` 和 `Stroke` 可重复，支持 `opacity` 和 `blend`。纯色使用 `color`，渐变使用 `kind="linear|radial|angular|diamond"` 和按位置递增或相等的 `Stop`。色标位置为 0 到 1。起点 `from`、终点 `to` 和第二轴端点 `axis` 使用相对坐标。画笔内的主题色在构建时解析，切换主题后需要重新构建或更新画笔。
- `Stroke` 接受 `inside`、`center`、`outside` 对齐方式。虚线 `dashes` 是成对的正数，`phase` 调整起点。一个组件最多使用一个 `Mask`，按透明度遮罩，不改变命中范围。
- 组件属性 `layer-blend-mode` 设置图层混合模式，`clip-path` 接受 SVG 路径数据或 `none`。图片可用 `object-position="25% 50%"` 调整焦点，用 `image-tint` 着色，传 `none` 清除。

### 自动绘制优化

`SvgView` 默认采用 `layer-cache="auto"`。有固有尺寸且源数据至少 8 KiB 的文档，从第二次绘制开始尝试复用本设备上的图层。内容更新会清空旧缓存，颜色空间、设备或分辨率变化时重新检查。单层最多 8 百万像素，宽高各不超过 8192 像素。自动缩放图层共用 64 MiB 的像素预算，超出时直接画矢量。这个预算不包含驱动开销或其他对象持有的快照。

可以用 `SetLayerCachingEnabled(false)` 保持矢量直绘，用 `true` 从首次绘制开始尝试缓存，省略参数恢复自动策略。XML 使用 `false`、`true` 或 `auto`。自定义画布和依赖背景的玻璃效果保留各自的更新规则。

## 高频更新与订阅

动态写入不可信的属性值时可调用 `element.TrySetAttribute(name, value, error)`。失败时检查诊断，再决定是否修正输入。用 `GetPaintRevision()` 比较子树绘制失效次数，已提交帧数由窗口的提交回调提供。布局声明可以通过 `SerializeLayoutXml(node, error)` 导出。具名动作可序列化，含 C++ 闭包的声明会得到明确诊断。

`clip-path` 接受 SVG 路径，可加 `evenodd ` 前缀实现空洞。`layer-color-matrix` 接受按行排列的 4 × 5 颜色矩阵，使用 `none` 清除。示例将红蓝通道对调。

```xml
<View width="64" height="64" background="#007aff"
      clip-path="evenodd M0 0H64V64H0Z M12 12H32V32H12Z"
      layer-color-matrix="0 0 1 0 0  0 1 0 0 0  1 0 0 0 0  0 0 0 1 0"/>
```


数值已知时直接调用 `SetWidth(240)`、`SetHeight(48)` 或 `SetSize({240, 48})`。这三个接口使用逻辑像素，拒绝负数和非有限值。需要百分比、自动尺寸或多个相关属性时，可以一次提交布局。整批先解析，任何一项无效都会保留原布局。重复属性按输入顺序生效。向 `SetLayout(properties, error)` 传入错误字符串，可取得首个无效属性的序号（从 1 开始）、名称和原因。

```cpp
auto card = std::make_shared<ElementGroup>();
if (!card->SetLayout({{"width", "100%"}, {"padding", "12"},
                      {"gap", "2%"}, {"align-content", "center"}})) {
    return;
}
auto token = card->Subscribe("selection-changed", [](ViewEvent& event) {
    // 在此同步读取事件参数。
}, EventPhase::BUBBLE);
```

将 `token` 保存在控制器里可以持续接收通知。它在析构或调用 `Reset()` 时自动解除订阅，组件销毁后安全失效。该接口依赖 `shared_ptr` 所有权。栈上的组件仍可使用 `AddEventListener` 和 `RemoveEventListener`。没有捕获和冒泡订阅时，语义事件仅在目标上派发。回调可以解除自己或下一项，在当前阶段中新加的回调从后续阶段或下一次派发开始生效。

使用 `xmake run ui_update_tests --benchmark` 测量更新开销。计数只覆盖当前线程上的普通 C++ `new` 与 `new[]`，不包括直接调用 `malloc`、对齐分配、系统及 GPU 内存。

## 从 XML 接入 C++

每个已注册的标签都可用 `ViewFactory::Create(tag)` 创建，也可写在 XML 中。用 `ViewFactory::GetRegisteredTags()` 可以取得当前构建实际启用的标签，包括别名和自定义注册。两种入口使用同一个 C++ 类型。XML 的普通组件属性最终交给该类型的 `SetAttribute(name, value)`。两个入口共用的构建器还负责主题、国际化、相对资源路径和部分属性的初始化顺序。

```xml
<Flex on-bubble-selection-changed="updateDetails">
  <TreeView id="files" bind-controller="files" indent="16" multi-select="true"/>
  <Button id="refresh" text="刷新" on-click="refreshFiles"/>
</Flex>
```

```cpp
LayoutOptions options;
options.bind_controller_ = [&](std::string_view name, Element& element) {
    auto* tree = dynamic_cast<TreeView*>(&element);
    if (name != "files" || !tree) {
        return false;
    }
    // InstallFileModel is supplied by the application.
    InstallFileModel(*tree);
    return true;
};
options.on_event_ = [&](std::string_view action, ViewEvent& event) {
    if (action == "refreshFiles") {
        RefreshFiles();
    } else if (action == "updateDetails") {
        UpdateDetails(event.GetTarget());
    }
};
std::string error;
auto root = BuildLayoutXml(layoutXml, options, error);
```

`bind-controller` 的值是应用定义的名字。构建器完成整棵树的属性、子节点和 XML 监听器安装后，按文档顺序调用解析器。此时可以查找兄弟节点、安装绘制回调或挂接数据源，窗口和布局尺寸要等到挂载之后才可用。结构错误不会触发绑定。解析器拒绝名字或类型时构建失败，返回包含行号和标签的错误。先前已执行的应用回调可能已有外部副作用，绑定时宜只配置组件本身。

`on-click` 对应 C++ 的 `AddEventListener("click", handler)`。祖先可用 `on-capture-click`、`on-bubble-click`，或在 C++ 中显式指定 `EventPhase`。用返回的 ID 调用 `RemoveEventListener` 可取消订阅。事件提供目标、当前接收节点、阶段和载荷。原生输入会根据命中、焦点及组件状态投递，文件拖入还需显式开启。自定义事件名合法，因此 XML 成功加载不能证明某个拼写会由控件发出。

宿主的通用事件包括 `pointer-down`、`pointer-move`、`pointer-up`、`pointer-cancel`、`scroll`、`context-menu`、`file-drop`、`key-command`、`text-input`、`focus` 和 `blur`。主题会话在已跟踪的根节点上发出 `theme-changed`。事件载荷从 `ViewEvent::GetValue()` 取得，指针位置以当前接收组件为坐标系。

## 共享数据、选择、命令与拖放

运行 `xmake run ui_gallery --component Models --locale zh-CN`，拖动照片、使用上移和下移按钮，再按 ⌘Z 或 Ctrl+Z 撤销。加 Shift 重做。这个示例只在需要时读取照片名称。下面的最小程序保留拖放与撤销。

```cpp
#include <ui/ui.h>
#include <ui/view/model/drag-drop.h>

int main() {
    using namespace XOS::UI;
    auto photos = std::make_shared<DataModel>([](RowId id, std::size_t) {
        return "IMG_" + std::to_string(id) + ".raw";
    });
    photos->ResetRange(1'000'000, 1);
    auto history = std::make_shared<CommandHistory>();
    auto undo = std::make_shared<Command>("撤销", [history] { history->Undo(); });
    undo->SetEnabled(false);
    auto token = history->Observe([history, undo] { undo->SetEnabled(history->CanUndo()); });

    auto scope = std::make_shared<Bindings>();
    scope->AddModel("photos", photos);
    scope->AddDragGroup("order", std::make_shared<DragDrop>(history));
    scope->AddCommand("undo", undo, Shortcut{'z'});

    Builder::Window window("照片顺序", 420, 360);
    window.Bind(scope).Content(Builder::Column().Padding(12).Gap(8).Children(
        Builder::ListView("photos").DragGroup("order").Height(280)
            .Attr("row-height", 28).Attr("accessibility-label", "照片"),
        Builder::Button().Command("undo").Height(32)
    ));
    return window.Show();
}
```

将上面的 `window.Bind(scope).Content(...)` 一行及其子节点换成 `window.Bind(scope).File("photos.xml");` 即可使用同一份数据、命令和历史。

```xml
<Column padding="12" gap="8">
  <ListView bind-model="photos" bind-drag="order" height="280"
            row-height="28" accessibility-label="照片"/>
  <Button bind-command="undo" height="32"/>
</Column>
```

| 需求 | C++ | XML |
| --- | --- | --- |
| 虚拟列表 | `SetDataModel(photos)` 或 `Builder::ListView("photos")` | `<ListView bind-model="photos"/>` |
| 树共享选择 | `BindSelection(photos)` 或 `.Selection("photos")` | `<TreeView bind-selection="photos"/>` |
| 多选 | `SetMultiSelect(true)` | `multi-select="true"` |
| 绑定按钮 | `SetCommand(undo)` 或 `.Command("undo")` | `<Button bind-command="undo"/>` |
| 同一进程内拖放 | `SetDragDrop(group)` 或 `.DragGroup("order")` | `bind-drag="order"` |

**数据与选择**　位置从 0 开始。行 ID 是唯一的 64 位无符号数，允许 0。连续 ID 用 `ResetRange(数量, 首个ID)`，任意排序用 `Reset(ids)`。排序、插入和删除都按 ID 保留仍存在的选择。仅内容变化时用 `Refresh(起始位置, 数量)`。读取文本、遍历选择、处理模型通知时禁止同步写回同一模型，写操作返回 false。所有模型变更和观察回调都在 UI 线程运行。启动后台任务前取 `BeginRequest()`，完成后切回 UI 线程调用 `Apply(request, ids)`。更新的数据请求、数据变更和成功提交都会使旧请求失效。

`Selection()` 提供 `Select`、`Toggle`、`SelectRange`、`Extend`、`SelectAll`、`Clear` 和按当前显示顺序的 `Visit`。树仍通过 `SetNodes` 提供层级，只映射同 ID、可见且可用的节点。列表和树的 `selection-changed` 返回主选中 ID 的十进制字符串，清空返回空串。`selection-set-changed` 返回选中项数量。键盘 Enter 和辅助技术激活列表行会发出 `item-activated`。默认行需要启用 Label。自定义行可传入 `SetDataModel(photos, create, bind)`，复用时用传入的位置重新读取 ID，选中外观通过 `ElementState::SELECTED` 设置。

**命令与生命周期**　`Bindings` 按窗口或布局共享，重名、重复快捷键和未知绑定会失败。快捷键支持主修饰键与英文字母，可加 Shift。文本编辑、输入法和弹层优先。按钮与 `MenuItem::FromCommand(undo)` 共享标题、勾选、启用状态。禁用和正在执行的命令拒绝再次调用。命令观察期间不接受对同一命令的状态写入。持有 `Observe` 或 `Register` 返回的句柄，析构或调用 `Reset()` 会解除订阅。自行挂载时向 `BuildLayout` 或 `BuildLayoutXml` 传入 `LayoutOptions{.bindings_ = scope}`，并通过 `host->SetBindings(scope)` 启用窗口快捷键。

**拖放与撤销**　内置列表重排一次移动一行，同窗口或跨窗口的列表须共享数据与拖放组。按 Esc、拖出接收区域、数据已更新或目标已失效时不会提交。自定义接收方通过 `DragDrop::Register` 提供接受条件、预览和提交回调，预览收到空坐标时应撤销指示。`Move(起点, 数量, 插入位置, history.get())` 以移动前的位置为准，传入 `Count()` 表示追加。历史默认最多保留 100 次操作，外部替换顺序后，过期撤销会返回 false。应用切换文档时可用 `Clear()` 清空历史。

## 虚拟表格

用 `xmake run ui_gallery --component TableView --locale zh-CN` 打开可编辑的照片表格。表头排序，拖动分隔线调宽，筛选框可按名称、格式、分辨率和时间搜索。该示例用 12 行数据演示交互。下面的只读示例按需提供百万行数据。

```cpp
#include <ui/ui.h>
#include <ui/view/controller/container/table-view.h>

int main() {
    using namespace XOS::UI;
    auto rows = std::make_shared<DataModel>([](RowId id, std::size_t column) {
        if (column == 0) return "IMG_" + std::to_string(id);
        return std::string(column == 1 ? "RAW" : "6048 × 4024");
    });
    rows->ResetRange(1'000'000, 1);
    auto scope = std::make_shared<Bindings>();
    scope->AddModel("photos", rows);
    Builder::Window window("照片", 480, 360);
    window.Bind(scope).Content(
        Builder::TableView("photos", "名称|格式|分辨率")
            .Attr("column-widths", "192|96|160").Attr("frozen-columns", 1)
            .Attr("accessibility-label", "照片").Height(320));
    return window.Show();
}
```

在相同的绑定作用域下可换用以下 XML。列宽和冻结数在解析列名后生效，属性顺序自由。

```xml
<TableView bind-model="photos" columns="名称|格式|分辨率"
           column-widths="192|96|160" frozen-columns="1"
           accessibility-label="照片" height="320"/>
```

| 用途 | C++ | XML 和默认值 |
| --- | --- | --- |
| 数据 | 共享持有的表格调用 `SetDataModel(rows)`，传空指针解绑 | `bind-model` 引用当前作用域的数据 |
| 列 | `SetColumns({{"名称", 192}, {"格式", 96}})`、`SetColumnWidth(0, 200)` | `columns` 用竖线分隔非空标题。标题本身含竖线时可用 C++ 结构。每列默认 144，`column-widths` 要求逐列给出 44 至 32767 的宽度 |
| 冻结与调宽 | `SetFrozenColumns(1)`、`SetAttribute("resizable", "false")` | `frozen-columns` 默认为 0，不超过列数。窄窗临时释放末尾冻结列，恢复宽度后自动冻结。`resizable` 默认开启 |
| 行和表头 | `SetRowHeight(34)`、`SetHeaderHeight(36)` | `row-height` 默认 34，`header-height` 默认 36，均支持 18 至 4096。表头高度设 0 可隐藏 |
| 样式 | 用 `SetAttribute` 设置右侧同名属性 | `font-size` 默认 13，范围 8 至 96。`empty-text` 默认空，`column-lines` 默认关闭，`smooth-scrolling` 默认开启，尊重系统减少动态效果偏好 |
| 主题 | 使用 `DesktopTable` 或按属性覆盖 | `text-color`、`header-background`、`header-text-color`、`grid-color`、`accent-color`、`row-hover-color`、`row-selection-color`、`scrollbar-thumb-color` |
| 排序 | `SetSortable(true)`、`RequestSort(0)`、`GetSort()` | `sortable` 默认关闭。监听 `on-sort-requested`，用返回的列号和 `GetSort()->descending_` 查询数据 |
| 编辑 | `SetEditable(true)`、`BeginEdit()`、`CommitEdit()`、`CancelEdit()` | `editable` 默认关闭，开启后还需要可写模型。Enter 或双击开始，Enter 提交，Esc 取消。输入法组合期间由编辑框处理按键 |
| 只读列 | `SetColumns({{"名称", 200}, {"大小", 80, false}})` | `column-editable="true|false"` 每列一个布尔值，默认全部允许。仍受整表开关与数据源限制。粘贴涉及只读列会整批拒绝 |

**选区与定位**　`SelectCell({行ID, 列号})` 以稳定 ID 选择，第二个参数传 true 扩选。行选择与其他绑定同一模型的控件共享。列从 0 开始，区间只属于当前表格。方向键、Home、End 和 Shift 扩选，Ctrl 或 ⌘ 加 A 全选。程序化定位调用 `RevealCell`。用 `CellAt` 和 `GetCellBounds` 进行局部坐标与可见矩形转换。`GetViewport()` 的行列区间左闭右开，冻结列区间单独为 `[0, frozen_)`。`ScrollTo(x, y)` 使用逻辑像素，横向从文字起始侧计算。

**排序与筛选**　表格发出排序请求，数据源负责排序或过滤。首次请求升序，同一列再次请求切换方向。没有监听器时请求返回 false。异步查询遵循共享模型的 `BeginRequest` 和 `Apply` 协议。数据量大时在索引或后台查询中产生新顺序，避免在 UI 线程逐个读取模型文本。示例中的筛选框是应用提供的控件。

**写入与复制**　构造 `DataModel(read, write)` 时，写入回调接收 `std::span<const DataModel::CellEdit>` 和 `std::string& error`。每项提供 `id_`、`column_` 和 UTF-8 的 `value_`。模型先检查行 ID，业务回调必须检查整批列号和值，整批成功才修改底层数据。失败时保持数据原样，写入错误说明并返回 false。成功后模型自动刷新受影响的行。回调在 UI 线程同步执行，避免阻塞和重入。名称不能留空等校验可参考[照片表格示例](../../benchmark/ui/samples/gallery/table-specimen.cc)。

`CopySelection()` 和 `Paste(text)` 只处理文本。宿主的复制粘贴快捷键通过系统剪贴板调用控件。按显示顺序复制制表符分隔的矩形，换行、制表符及双引号使用双引号转义。粘贴从当前格开始，行宽不一致、越界、编码异常或超过 100,000 格或 8 MiB 时拒绝整批。选择、焦点或数据发生变化会废弃待返回的剪贴板请求。内联编辑器是单行输入框，含换行的值可通过批量粘贴写入允许多行的数据源。

**事件**　C++ 使用 `AddEventListener`，XML 在同名事件前加 `on-`。`current-cell-changed`、`cell-activated`、`column-resized`、`sort-requested`、`cell-edited` 返回数值列号，`GetCurrentCell()` 可取当前 ID。`selection-changed` 和 `selection-set-changed` 沿用列表的行语义。`cells-pasted` 返回成功写入的格数。`edit-rejected` 返回错误消息，也可读取 `GetEditError()`。`scroll-changed` 返回纵向逻辑偏移，两轴位置由 `GetScrollX()`、`GetScrollY()` 取得。

## 虚拟树表

运行 `xmake run ui_gallery --component TreeTableView --locale zh-CN` 查看项目目录。首列显示层级，可冻结。点箭头展开和折叠，双击名称重命名，点表头对各目录的同级条目排序。示例使用内存数据，不读写磁盘。

```cpp
#include <ui/ui.h>
#include <ui/view/controller/container/tree-table-view.h>

int main() {
    using namespace XOS::UI;
    constexpr TreeNode nodes[] = {{0, 0, true}, {1, 1}, {2, 1}};
    auto files = std::make_shared<DataModel>([](RowId id, std::size_t col) {
        static constexpr const char* cells[][2] = {
            {"设计", "文件夹"}, {"首页.fig", "Figma"}, {"封面.png", "PNG"}
        };
        return std::string(cells[id][col]);
    });
    if (!files->SetNodes(nodes)) return 1;
    auto scope = std::make_shared<Bindings>();
    scope->AddModel("files", files);
    Builder::Window window("项目文件", 420, 320);
    window.Bind(scope).Content(
        Builder::TreeTableView("files", "名称|类型")
            .Attr("column-widths", "252|124").Attr("frozen-columns", 1)
            .Attr("indent", 16).Attr("accessibility-label", "项目文件").Height(260));
    return window.Show();
}
```

在同一个 `Bindings` 作用域中使用等价的 XML。

```xml
<TreeTableView bind-model="files" columns="名称|类型" column-widths="252|124"
    frozen-columns="1" indent="16" accessibility-label="项目文件" height="260"/>
```

| 用途 | 接口与约定 |
| --- | --- |
| 数据 | `DataModel::SetNodes(nodes)` 接收先父后子的完整前序数组。根深度为 0，每次向下最多一级。重复 ID 或跳级返回 false 并保留原状态。可先用 `SetNodes({})` 绑定空树。普通平面模型不能直接绑定到树表 |
| 简写 | 已由 `shared_ptr` 持有的树表可直接调用 `SetNodes(nodes, read, write)`。给出读写回调会创建新模型，省略两者则更新绑定的模型。回调在 UI 线程执行。列定义和事件沿用[虚拟表格](#虚拟表格) |
| 定位 | `GetNodeCount()` 包含折叠的节点。`GetNode(id)`、`ParentId(id)`、`HasNextSibling(id)` 可查询折叠子树内的节点。模型的 `Count()`、`IdAt(row)`、`IndexOf(id)` 和树表的 `GetVisibleCount()`、`GetVisibleNode(row)`、`GetVisibleIndex(id)` 按展开后的顺序计数，包含屏幕外的行 |
| 展开 | `SetExpanded(id, true)`、`IsExpanded(id)` 和 `GetDisclosureBounds(id)`。展开按钮的局部矩形按可见区域裁切。`RevealCell({id, column})` 会打开祖先并滚动到目标。`indent` 默认 16，允许 8 至 48。`show-icons` 默认开启，也可用 `SetIndent` 和 `SetShowIcons` 设置。首列小于 80 时隐藏图标，深层缩进会给名称留出空间 |
| 事件 | 通过控件展开或折叠时，`node-expanded` 和 `node-collapsed` 提供十进制 ID **字符串**，XML 用 `on-node-expanded` 和 `on-node-collapsed`。重复设置同一状态不发事件。模型直接更新、程序化定位和其他视图的变化使用 `DataModel::Observe` 跟踪 |
| 键盘 | 第一列按右键展开，再按右键到第一个可操作的后代。左键折叠或回到父节点。RTL 下左右镜像。上下键跳过禁用行。Shift 加方向键扩选，F2 编辑，Esc 取消 |
| 选中和编辑 | 折叠会移除不可见的选区。仅选中子节点时，焦点记录回到折叠的父节点。重新展开不会自动选中新出现的行。通过树表折叠会尝试提交编辑，校验失败保留输入和展开状态。数据源主动替换结构或隐藏正在编辑的记录会结束编辑，应用可先调用 `CommitEdit()` 确认草稿 |
| 排序和按需加载 | 结构更新使用 `SetNodes` 或 `BeginRequest()` 与 `ApplyNodes(request, nodes)`。按同级排序，连同子树一起移动，保留需要的展开标记。节点尚未加载子项时可设 `expandable_ = true`。在展开事件中发起请求，将完整结果交回 UI 线程。新请求、后续折叠或数据修改会使旧结果失效 |

完整快照需一次遍历并建立索引。滚动只读取可见单元格，折叠通过区间修改可见数量。回调中可直接用 `change.PreviousId(row)` 找到原来的记录。如果保留变更对象，模型会额外保存旧可见区间，开销随可见区间数量增长。只需滚动锚点时，保存稳定 ID 即可。

## 虚拟网格

`GridView` 适合缩略图、图标与素材库。可用 `xmake run ui_gallery --component GridView --locale zh-CN` 打开百万项示例，切换紧凑与大图。拖动窗口或改变显示缩放时，网格自动计算可用宽度、列数和像素边界。应用只需提供逻辑尺寸和数据。

```cpp
#include <ui/ui.h>
#include <ui/view/controller/container/grid-view.h>

int main() {
    using namespace XOS::UI;
    auto assets = std::make_shared<DataModel>([](RowId id, std::size_t) {
        return "素材 " + std::to_string(id + 1);
    });
    auto scope = std::make_shared<Bindings>();
    if (!assets->ResetRange(1'000'000) || !scope->AddModel("art", assets)) return 1;
    Builder::Window window("素材库", 600, 400);
    window.Bind(scope).Content(
        Builder::GridView("art").Attr("item-width", 116).Attr("item-height", 90)
            .Attr("item-gap", 6).Attr("multi-select", "true")
            .Attr("accessibility-label", "素材库").Height(282));
    return window.Show();
}
```

使用同一个 `Bindings` 时，对应的 XML 为

```xml
<GridView bind-model="art" item-width="116" item-height="90" item-gap="6"
          multi-select="true" accessibility-label="素材库" height="282"/>
```

| 需求 | 接口与行为 |
| --- | --- |
| 自动换列 | `columns="auto"` 或 `SetColumns(0)`。默认宽度下限 128，高度 96，间距 8。可用空间小于宽度下限时收窄到一列。固定列数从 1 到 1024，实际列数受物理像素数限制 |
| 统一尺寸 | `SetItemSize(width, height)` 和 `SetItemGap(gap)`。宽高为 1 至 32767，间距为 0 至 32767。无效值保留原状。网格只支持等高项，变高数据用 ListView |
| 取数与复用 | `SetDataModel` 使用共享行 ID 和选区。也可用 `SetItems(count, create, bind)`。仅挂载可见行与上下各一行缓冲，复用时应刷新全部与记录有关的内容。滚动后用 ID 查找，避免长期持有复用的元素 |
| 自定义内容 | 在作用域中注册 `scope->AddItemTemplate("tile", create, bind)`，再用 `.ItemTemplate("tile")` 或 `item-template="tile"`。必须同时提供模型。列表也支持具名模板。模板负责自己的外观与选中反馈，见[素材示例](../../benchmark/ui/samples/gallery/grid-specimen.cc) |
| 交互与定位 | `GetViewport()` 的 `[first_, end_)` 不含缓冲。用 `ItemAt` 命中本地逻辑坐标，间隙和末行空格返回空值。`GetItemBounds` 返回可见部分。`ScrollToIndex` 按索引滚动，`RevealItem` 按稳定 ID 最小幅度滚动 |
| 键盘与辅助功能 | 上下按行、左右按项，RTL 镜像左右键。支持 Home、End、Enter、多选下的 Shift 范围选择和全选。可绑定 `bind-drag` 对平面模型重排。辅助技术按逻辑项访问，项名称由模型提供 |
| 默认样式 | `item-background`、`item-border-color`、`item-radius`、`accent-color` 与 ListView 的文本、悬停、选择色。默认圆角 8，物理边框 1 像素 |

## 逐组件对照

下表列出组件特有的常用属性、操作和通知。各行还共享 Element 的尺寸、布局、可见性、透明度、主题状态、变换和事件接口。“通用事件”指适用的指针、焦点、键盘等事件；纯展示节点无需模拟值变化。操作栏中的命令可从 XML 绑定的应用动作调用。

| 组件及 XML 别名 | XML 配置示例 | C++ 操作或运行时资源 | 可监听的特有事件示例 |
| --- | --- | --- | --- |
| Element / View | tooltip、opacity、width、height、layer-blur、layer-blend-mode、clip-path | SetLayout、SetSize、SetBackgroundFills、SetOutlineStrokes、RequestFocus | Subscribe、EmitEvent |
| ElementGroup / ViewGroup / Flex / Column / Row / LinearLayout / RadioGroup | 子节点、gap、padding | AddChild、InsertChild、RemoveChild、FindViewById | 捕获和冒泡后代事件 |
| Label / TextView / Text | text、text-overflow、link-target | SetText、设置字体及链接 | link-activated、link-open-failed |
| Button / ImageButton | text、icon、svg-icon-src、icon-size、icon-gap、bind-command | SetIconView、SetIconSize、GetIconSize、SetOnClick、SetCommand | click |
| CheckBox | checked | SetChecked、SetOnCheckedChanged | checked-changed |
| RadioButton | group、checked | SetChecked、切换同组选择 | checked-changed |
| Switch | checked | SetChecked、SetToggleAnimationEnabled | checked-changed |
| TextField / EditText / Input / Password | text、placeholder、input-type、multiline | SetText、SetCaretWidth、SetSelection | text-changed、submit |
| Slider / SeekBar | value | SetValue、SetOnValueChanged | drag-started、value-changed、drag-ended |
| ProgressBar | value | SetValue、GetValue | value-changed |
| ActivityIndicator | running、color | SetRunning、IsRunning | running-changed |
| Divider | orientation | SetAttribute | 通用事件 |
| SpinBox / DoubleSpinBox | range、step、value；小数精度 decimals | SetValue、GetValue | value-changed |
| SegmentedControl | items、selected-index、selected-color、selected-text-color | SetItems、SetSelectedIndex、SetOnSelectionChanged | selection-changed |
| Breadcrumb | items、max-visible、text-color、current-color | SetItems、SetMaxVisible、SetOnNavigate | navigate |
| Toast | kind、title、message、meta、progress、action、secondary、duration-ms | Show、SetProgress、Dismiss | action、dismissed |
| ComboBox | items、selected-index、popup-row-height | SetItems、SetSelectedIndex、OpenOptions | selection-changed |
| CalendarView | date、minimum-date、disabled-dates | SetDate、SetRange、SetDisabledDates | date-changed、date-selected |
| DatePicker / DateRangePicker | date 或 date-range、placeholder | 设置选择，打开或关闭日历 | click、clear、date-changed、date-input-invalid；区间模式使用 date-range-changed、date-range-input-invalid |
| ImageView | src、object-fit、object-position、image-tint | LoadFile、SetImage | 通用事件；加载结果由调用方检查 |
| SvgView | src、svg、content-fit、layer-cache | LoadFile、SetSvg、SetLayerCachingEnabled | 通用事件；加载结果由调用方检查 |
| GifView / gif-view | src、autoplay、loop、speed | LoadMemory、播放和定位 | finished、playback-error |
| LottieView | src、json、progress、loop、speed | Play、Pause、Seek | finished |
| CanvasView | layer-cache | SetPaintCallback、GetCanvasMetrics | 绘制通过 C++ 回调；输入走通用事件 |
| CanvasBoard / canvas-board | layer-cache | Draw、Replace、GetCanvasMetrics | 应用主动提交绘制；输入走通用事件 |
| VideoView | src、hardware-acceleration、volume、autoplay | OpenFile、OpenUrl、Seek、Status | playback-changed |
| NerionView | 尺寸、布局、变换 | SetScene、SetContent，挂接 Nerion 场景 | 通用事件；场景对象由应用提供 |
| ScrollBar | content-size、viewport-size、offset | SetMetrics、SetOnScroll | scroll-changed |
| ScrollView | scroll-y、scrollbar、smooth-scrolling、子节点 | ScrollTo、GetScrollOffset | scroll-changed |
| TableView | bind-model、columns、column-widths、column-editable、frozen-columns、row-height、header-height、editable、sortable、resizable | SetColumns、SetDataModel、SelectCell、RevealCell、BeginEdit、CommitEdit、CopySelection、Paste | current-cell-changed、sort-requested、column-resized、cell-activated、cell-edited、cells-pasted、edit-rejected |
| GridView | bind-model、item-template、columns、item-width、item-height、item-gap、multi-select、bind-drag | SetItemSize、SetColumns、SetItemGap、GetViewport、ItemAt、GetItemBounds、RevealItem | selection-changed、selection-set-changed、item-activated、scroll-changed |
| TreeTableView | 同 TableView，另有 indent、show-icons | SetNodes、SetExpanded、IsExpanded、GetVisibleNode、GetVisibleIndex、RevealCell | node-expanded、node-collapsed 和表格事件 |
| ListView / RecyclerView | row-height、scrollbar、smooth-scrolling、multi-select、bind-model、bind-drag、row-text-color、row-hover-color、row-selection-color | SetItems、SetMeasuredItems、SetDataModel、SetDragDrop、ScrollToIndex | scroll-changed、selection-changed、selection-set-changed、item-activated |
| TreeView / tree-view | row-height、indent、multi-select、drag-enabled、bind-selection、图标 | BindSelection、SetNodes、InsertNodes、SetExpanded、SetIconProvider、SetDropFilter | selection-changed、selection-set-changed、node-activated、node-expanded、node-collapsed、节点移动及搜索事件 |
| TabView | selected-index、TabPage 子节点 | Select、GetSelectedIndex | selection-changed |
| TabPage | title、子节点 | SetAttribute、GetTitle | title-changed |
| StackedView | current-index、子节点 | SetCurrentIndex、SetCurrentView | current-changed |
| Carousel | default-index、current-index、transition-duration | To、GetCurrentIndex、SetOptions | current-changed |
| SplitView | orientation、divider-size、子节点 | SetOrientation、SetDividerSize | divider-moved |
| SplitPane | weight、minimum-size | SetWeight、SetMinimumSize | 通用事件；分隔条变动监听 SplitView |
| Charts / charts | title、legend、tooltip、chart-palette | 设置数据系列、散点、图关系等 | item-activated、legend-changed、zoom-changed |
| ConsoleView / Console | prompt、history-limit、max-lines | AppendOutput、SubmitCommand、ClearOutput | command |
| sublime-editor | language、line-numbers、tab-width、vertical-scrollbar | SetLineNumbersVisible、继承文本编辑接口 | 继承 text-changed 等文本事件 |
| RichText | delta、selectable、内联 Run / Image / Break | SetDocument、SetDelta、SetSelection | selection-changed、link-activated |
| RichEditor | delta、read-only、字号 | SetDelta、GetDelta、设置选区和格式 | delta-changed、selection-changed、format-changed |
| MarkdownView | markdown、src、Markdown 样式 | SetMarkdown、SetImageResolver | 继承 RichText 的选区和链接事件 |
| MarkdownEditor | markdown、src、编辑器属性 | SetMarkdown、RefreshPreview | markdown-edited、继承的文本事件 |
| WebView | src、html、user-agent | Reload、StopLoading、EvaluateJavaScript、GetNavigationState | navigation-request、navigation-started、navigation-finished、navigation-failed |

WebView 的上述事件使用 `std::get_if<WebNavigationEvent>(&event.GetValue())` 读取 URL 和原生错误。对 `navigation-request` 调用 `PreventDefault()` 可以阻止导航。XML 监听器放行后，已有 C++ 导航 delegate 仍可拒绝。请求后的三个里程碑只用于通知。脚本执行结果由发起调用的回调接收。

TreeView 的其他语义事件包括节点数据的 `nodes-changed`、`node-enabled`、`node-disabled`、`node-moved`、`nodes-moved`，上下文菜单的 `node-context-menu`，查找定位的 `node-found`、`search-miss`、`node-revealed`，以及滚动动画的 `scroll-animation-started`、`scroll-animation-finished`、`scroll-animation-cancelled`。

专属通知的覆盖范围取决于组件。RichEditor 发出选区变化事件，基础 TextField 的选区变化钩子目前留给派生类。ImageView 和 SvgView 提供同步加载结果。部分 setter 有意静默，例如 CheckBox::SetChecked 更新状态，用户改变勾选时才发出 checked-changed，双向绑定可以据此避免反馈循环。注册表支持列举标签，当前公开 API 尚不能枚举一个组件的全部属性、事件名和载荷类型。上表列出常用入口，精确参数和返回值以对应头文件为准。

## 折叠面板与像素对齐

C++ 页面可用 `UI::SlidingPane` 在水平布局中折叠侧栏。外层控制可见宽度，内层保持展开时的尺寸，文字和图像在动画中保持原有排版。父容器需要在动画期间留在视图树中。

```cpp
auto pane = std::make_shared<UI::SlidingPane>(240, true);
row->AddChild(pane);

auto body = std::make_shared<UI::ElementGroup>();
body->SetSize("240", "100%");
body->SetAttribute("position", "absolute");
body->SetAttribute("top", "0");
body->SetAttribute("right", "0");
pane->AddChild(body);

pane->Show(expanded, allowMotion);
```

左栏内层锚定右边，右栏内层锚定左边。用户中途反向操作时可再次调用 `Show`，动画从当前边缘继续。启用减少动态效果时传入 `false` 作为第二个参数。临时隐藏面板可调用 `SetAvailable(false)`，恢复可用性时保留用户的展开偏好。整个页面重建时，对相同展开宽度的新面板调用 `Resume(*oldPane)` 可接续动画。

`SetOnExtentChanged` 提供布局实际使用的宽度。需要同步其他控件时共享这个值，避免分别取整。`SetOnPresentationChanged` 用于展开前准备内容和完全收起后释放内容。回调中请弱引用宿主，防止互相持有。

`UI::Hairline(color, vertical, dashed)` 在一个逻辑单位的布局槽内绘制一个物理像素的分隔线。水平线设置宽度，竖线设置高度。最后两个参数默认均为 `false`。

`xmake build ui_motion_tests` 和 `xmake run ui_motion_tests` 验证不同刷新率、额外绘制、反向切换、缩放比例和分隔线。

## 工具提示、导航与通知

下面两段声明使用同一组属性和事件，命名动作交给应用实现。工具提示需要启用 Label。索引从 0 开始，事件值为十进制索引字符串。

- `SegmentedControl` 和 `TabView` 各占一个 Tab 停靠点。左右键沿界面的实际方向循环切换，Home 和 End 移到首尾，跳过隐藏或禁用的选项。代码切换选项时，焦点只在原本已聚焦的选择栏内跟随。
- `RadioButton` 可以用方向键在同一父容器、同一组的可用选项之间切换。
- `Breadcrumb` 保留根和末尾。超过 `max-visible` 的中间路径可从省略号菜单访问。键盘打开时默认高亮第一项，回车即可进入。应用收到导航事件后决定是否更新路径。

```cpp
namespace UI = XOS::UI::Builder;
auto content = UI::Column().Gap(12).Children(
    UI::Breadcrumb("工作区|设计|桌面端|海岸线").On("navigate", "open-folder"),
    UI::SegmentedControl("概览|动态|文件").SelectedIndex(1).OnSelectionChanged("change-view"),
    UI::Button("导出").Tooltip("导出所选图片").OnClick("export"),
    UI::Toast("正在备份工作区", "设计资源 · 136 MB / 200 MB")
        .Attr("kind", "backup").Attr("progress", "0.68").Attr("meta", "68%")
);
```

```xml
<Column gap="12">
  <Breadcrumb items="工作区|设计|桌面端|海岸线" on-navigate="open-folder"/>
  <SegmentedControl items="概览|动态|文件" selected-index="1" on-selection-changed="change-view"/>
  <Button text="导出" tooltip="导出所选图片" on-click="export"/>
  <Toast kind="backup" title="正在备份工作区" message="设计资源 · 136 MB / 200 MB"
         progress="0.68" meta="68%"/>
</Column>
```

`items` 用竖线分隔，空字符串清空数据，空项和越界索引会被拒绝。标题本身包含竖线时可直接传 `SetItems(std::vector<std::string>)`。工具提示也可用 `SetTooltip` 更新，空字符串清除。默认等待 480 毫秒，宿主可用 `SetTooltipDelay` 调整。提示跟随悬停或键盘焦点，按 Esc 关闭。

`<Toast>` 是内嵌卡片，默认一直显示。使用 `kind="info|success|backup|invite"` 中的一种，`progress` 取 0 到 1，空字符串隐藏进度。设置 `action` 和 `secondary` 指定按钮文字，`on-action` 接收 `primary` 或 `secondary`，调用 `PreventDefault()` 可保持卡片打开。`on-dismissed` 还可收到 `closed`、`timeout` 或 `replaced`。元数据 `meta` 由应用提供。

在应用动作里，传入已挂载的元素即可弹出卡片。根容器需要能接收绝对定位子节点。普通卡片默认 5 秒后消失，悬停或键盘操作时暂停计时，带操作或进度的卡片默认保留。显式时长 `duration-ms` 为 0 表示常驻，上限 24 小时。窗口最多同时保留三张，超出时最旧卡片先关闭。返回的句柄可更新进度或主动关闭。

```cpp
#include <ui/view/x/notification.h>

void OnExported(XOS::UI::ViewEvent& event) {
    using namespace XOS::UI;
    Toast::Show(event.GetTarget(), {.title_ = "导出完成",
                                    .message_ = "已保存 12 张图片",
                                    .kind_ = ToastOptions::Kind::SUCCESS});
}
```

需要桌面通知时在应用动作里调用 `Notification::Show(owner, {.title_ = "导出完成"}, done)`。回调报告 `SYSTEM`（平台已接受请求）、`IN_APP`（已创建应用内卡片）或 `UNAVAILABLE`。系统是否实际展示取决于桌面策略。框架不会主动申请通知权限。macOS 前台、缺少应用标识或未授权时使用应用内提示。Windows 可通过第四个参数传入注册的应用标识，Linux 通过可选 GIO 接入会话通知服务。需要响应按钮、更新进度或精确控制样式时直接使用 `Toast::Show`。

## 原生窗口与弹层

使用 `UI::Window("工具").Glass()` 请求平台原生材质。根节点上的 `window-backdrop="window"` 等价。`GetBackdropState()` 可检查请求、提供者、透明通道和回退状态。详见[系统窗体材质](README.md#系统窗体材质)。


| 服务 | 打开与控制 | XML 如何参与 |
| --- | --- | --- |
| Notification | Notification::Show，报告系统受理、应用内回退或不可用 | XML 按钮绑定命名动作，宿主显式发送 |
| Popup | Open、OpenToolWindow、Resize、Close | XML 定义锚点和内容，由应用动作打开 |
| Dialog | Dialog::Open，传入 owner 和内容树 | BuildLayoutXml 可构建内容，宿主打开模态窗口 |
| MenuWindow | MenuWindow::Open，传入菜单项、动作和锚点 | 按钮或 context-menu 动作打开，菜单模型由 C++ 提供 |
| Alert | Show 和完成回调，危险操作默认聚焦取消 | XML 绑定应用动作，动作传入标题、说明与操作文字 |
| MessageBox | Show 和完成回调，区分选择与取消 | XML 绑定应用动作，动作设置选项并接收结果 |
| ColorPickerWindow | Open，预览和完成回调 | XML 绑定应用动作，动作提供初值和回调 |
| FilePickerWindow | Open / OpenFiles，完成回调返回路径 | XML 绑定应用动作，动作提供筛选条件与回调 |

这些服务由应用动作控制生命周期。应用还可用 OpenLayoutWindow 从 XML 文件构建普通窗口内容。列表行工厂、树数据源、SkCanvas 绘制、3D 场景和异步结果均可从具名控制器接入。
