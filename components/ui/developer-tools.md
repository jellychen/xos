# 从一个窗口开始

JavaScript 开发见 [脚本接入与两个建窗示例](scripter/README.md)。C++ 应用可以独立使用以下扩展点。

- 在窗口构建器上调用 `.Component<MyMeter>("Meter")`，即可在该窗口的 C++ 布局和 XML 内使用同一个原生类型。需要传构造参数时可提供返回共享指针的工厂。
- `UI::Canvas([](SkCanvas& canvas, const SkRect& bounds) { ... })` 接收局部逻辑坐标。每帧都变动的内容可设置 `.LayerCache(false)`。用 `.OnCreate<MyMeter>([](MyMeter& meter) { ... })` 在应用属性后初始化实例。含 C++ 回调的节点无法序列化到 XML。
- `view.Animate().Value(12, 92, [](double value) { ... }).Ease("linear").Play(200)` 把自定义值交给原生动画调度器。用 `.OnUpdate(...)` 观察进度，用 `.Paused()` 或 `.Reverse()` 指定启动方式。回调捕获的对象应在动画执行期间保持有效。

普通界面可以只用一个头文件。状态由应用管理，按需在事件回调里调用控件方法。

```cpp
#include <ui/ui.h>
#include <cstdio>
namespace UI = XOS::UI::Builder;

int main() {
    return UI::Window("Notes", 480, 320)
        .Content(UI::Column().Padding(20).Gap(12).Children(
            UI::Text("Notes"),
            UI::Input("Title").Id("title"),
            UI::Button("Save").Transition().OnClick([] { std::puts("Save"); })))
        .Show();
}
```

已有主循环时用 `Open(app, error)` 并保留返回的宿主。测试可以用 `Build(error)` 构建分离的控件树。通过 `UI::Find<T>(event, id)` 找到事件所在窗口的控件，使用前检查返回值。需要访问具体类型的方法时包含相应控件头文件。

## C++20 条件和列表

`Children` 和 `Grid` 可以混排单个控件、可选控件和控件列表。下面的标题栏留出 56 个逻辑像素供拖动，按钮单独接收点击。

```cpp
namespace UI = XOS::UI::Builder;

auto Panel(bool showHint, std::function<void(int)> choose) {
    return UI::Column().Gap(8).Children(
        UI::Row().Height(56).PaddingHorizontal(16).WindowDrag().Center().Children(
            UI::Text("缩放").Grow(1),
            UI::Button("重置").WindowDrag(false).OnClick([choose] { choose(100); })),
        UI::If(showHint, [] { return UI::Text("选择缩放比例"); }),
        UI::Row().Gap(6).Children(
            UI::ForEach(std::views::iota(1, 5), [choose](int step) {
                const int percent = step * 50;
                return UI::Button(std::to_string(percent) + "%")
                    .OnClick([choose, percent] { choose(percent); });
            })));
}
```

`UI::If` 条件为假时不调用工厂，也不产生空白间距。`UI::ForEach` 在构建时遍历一次，按原顺序插入同级控件。事件回调会保留到交互时，循环变量应按值捕获。大量数据请使用虚拟列表。

表单可直接使用 `Input().OnTextChanged(...)`、`CheckBox("同步").OnCheckedChanged(...)`、`Slider(0.5f).OnValueChanged(...)` 和 `ComboBox("浅色|深色").SelectedIndex(0).OnSelectionChanged(...)`。回调可以接收 `ViewEvent&`，也可以无参。应用自行管理状态。

## 按 ID 操作运行中的界面

在 UI 线程中用 `UI::Document doc(event)` 访问当前事件所在的控件树。也可传入 `*host` 或 `Build` 返回的根节点。C++ 的 `.Id("status")` 和 XML 的 `id="status"` 使用同一套查找逻辑。选择器只支持 `#id`。

```cpp
auto panel = UI::Column().Gap(8).Children(
    UI::Text("等待操作").Id("status"),
    UI::Column().Id("items"),
    UI::Button("添加").OnClick([](XOS::UI::ViewEvent& event) {
        UI::Document doc(event);
        auto status = doc.QuerySelector("#status");
        auto items = doc.GetElementById("items");
        if (!status || !items) return;
        std::string error;
        auto button = doc.AppendChild(*items,
            UI::Button("点击移除").OnClick([](XOS::UI::ViewEvent& e) {
                e.GetTarget().Remove();
            }), error);
        status->SetTextContent(button ? "已添加" : error);
    }));
```

`doc.QuerySelector<TextField>("#name")` 可直接取得指定类型，未找到或类型不匹配时返回空指针。控件沿用 `SetAttribute`、`Subscribe` 和 `RequestFocus` 等接口。插入到指定节点前使用 `doc.InsertBefore(*sibling, node, error)`。插入时会检查重复 ID，如需主题或自定义工厂可传入第四个参数 `LayoutOptions`。

`Document` 持有构造时的根节点。事件回调内按需构造即可，避免捕获整个文档造成循环引用。替换根节点后重新获取文档。

## 窗口定位、拖动与焦点

运行 `ui_quick_start --palette` 可以体验九宫格定位。加上 `--cpu` 可切换到 CPU 渲染。先在编辑器里放好输入光标，再点击浮窗按钮，继续打字即可检查焦点是否留在编辑器。

```cpp
using namespace XOS::UI;
namespace UI = XOS::UI::Builder;
UI::Window palette(WindowOptions{.title_ = "工具", .width_ = 300, .height_ = 160,
    .borderless_ = true});
palette.Role(WindowRole::TOOL).Place(WindowAnchor::TOP_RIGHT).Focusable(false)
    .OnPointer([](Window::PointerPhase phase, const PointerEvent& event) {
        // ENTER 和 LEAVE 表示跨越客户区边界，INPUT 携带具体输入事件。
    })
    .Content(UI::Row().WindowDrag().Height(36).Children(
        UI::Text("拖动这里").Grow(1), UI::Button("操作").WindowDrag(false)));
std::string error;
auto host = palette.Open(*app, error);
if (host) {
    bool moved = host->GetWindow()->Place(WindowAnchor::CENTER);
    // 定位失败时可保留系统分配的位置。
}
```

`WindowOptions::anchor_` 指定初始位置。运行时调用 `Place` 一次定位一次，之后仍可拖走。按工作区计算外框，空间不足时尝试缩小。最小尺寸和系统窗口管理策略可能限制结果。

| 左 | 中 | 右 |
| --- | --- | --- |
| TOP_LEFT | TOP | TOP_RIGHT |
| LEFT | CENTER | RIGHT |
| BOTTOM_LEFT | BOTTOM | BOTTOM_RIGHT |

- 创建时设置 `focusable_ = false` 让工具窗接收鼠标操作并保留原窗口的键盘焦点。默认允许激活。模态窗口需要焦点。用 `IsFocusable()` 查询策略。
- 拖动区可用 `Element::SetWindowDrag` 或 XML 属性 `window-drag="true"` 指定。交互子项可设为 `false`，用 `auto` 恢复默认判断。允许最大化时双击拖动区可最大化或还原。
- `SetPointerHandler` 观察窗口输入，`IsPointerInside()` 查询鼠标是否在客户区内。坐标使用客户区逻辑单位。按下后直接在窗外松开时，先收到一次 `LEAVE`，再收到松开的 `INPUT`。离开事件携带最后一次在客户区内记录的位置，松开事件携带实际松开位置。后续的系统离开通知不会重复触发 `LEAVE`。
- 触控板的惯性滚动和手势结束事件仍会传递给输入处理器。它们可能带有旧坐标，因此不会单独触发 `ENTER` 或改变鼠标位置。

Windows 使用显示器工作区。设置 `focusable_ = false` 后，窗口定位和允许的最大化、最小化、还原操作都保留原窗口的键盘焦点。macOS 使用可见区域和非激活面板。X11 向窗口管理器提交工作区位置及焦点提示，最终结果取决于窗口管理器。

Wayland 普通顶层窗口由合成器定位，初始位置可能被忽略，运行时 `Place` 返回 false。非激活浮窗需要 layer-shell v2 或更新版本，可激活的定位工具窗需要 v4 的按需焦点能力。缺少所需协议时这类工具窗创建失败，请检查 `Open` 的返回值和错误信息。图层窗口不支持普通顶层窗口的系统拖动操作。

## 复用组件

仅在 C++ 中复用时，普通函数返回 `LayoutNode` 即可。需要和 XML 共用时，把同一份模板注册到窗口。每次构建会产生独立实例。

```cpp
auto card = UI::Column().Padding(12).Gap(8).Radius(10).Children(
    UI::Row().Children(UI::Slot("header")), UI::Slot());

UI::Window app("Cards");
app.Component("Card", card).Xml(R"(
    <Card id="settings">
        <Text slot="header" text="Settings"/>
        <Button text="Save" on-click="save"/>
    </Card>)");
app.Action("save", [] { std::puts("Save"); });
return app.Show();
```

C++ 中用 `UI::View("Card").Children(UI::Text("Settings").InSlot("header"), UI::Button("Save").OnClick("save"))`。调用方的属性覆盖模板根节点同名属性。没有名字的子项进入默认插槽，同一插槽可接收多个子项。模板内避免重复使用固定 ID。未知插槽、循环展开、重复 ID 都会产生构建错误。模板展开有 128 层和 65,536 个节点的保护上限。未注册模板的普通界面跳过展开。若控件需要自定义绘制、测量和输入处理，使用现有的 `ViewFactory::Register<T>`。

`UI::Grid(160, first, second, third).Gap(8)` 使用 Yoga 换行，160 是单元格的基准宽度，最后一行平分剩余空间。需要跨行跨列的复杂表格请单独设计布局。按钮可用 `.Icon("save.svg")` 或 `.Icon("save.png")`。交互动画用 `.Transition()`，属性动画用 `.Animate(...)`。

常用动作通过 `.Action()` 和 `on-click` 复用。需要拦截或观察事件时使用 `on-capture-*` 与 `on-bubble-*`。未被控件消费的快捷键由 `ElementHost::SetShortcutHandler` 接收。后台计算使用 `Common::PostTaskAndReply`，回复里检查目标弱引用、宿主和窗口是否仍有效。关闭页面时取消尚未开始的任务。样式用 `Theme::SetStyle` 及其父样式，主题色运行时更新使用 `ThemeSession`。

## Studio

预览中的输入框使用稳定的 `id` 时，重载会尝试把键盘焦点恢复到同类型控件。输入法组合期间自动刷新会延后。外部修改和本地编辑冲突时会保留本地内容，撤回到上次读入的文本后会自动载入最新外部版本。

在产物目录执行，Windows 可加上 .exe 后缀。

```sh
ui_studio --new Notes
ui_studio Notes/layout.xml
ui_studio --schema layout.xsd
ui_studio --check Notes/layout.xml
ui_studio --snapshot preview.png Notes/layout.xml
```

`--new` 只写入新目录。生成的程序通过具名动作和 `Label::SetText` 更新计数。使用已安装的 XOSUI CMake 包并配置匹配的外部依赖后，执行 `cmake -S Notes -B build`、`cmake --build build --config Release` 和 `ctest --test-dir build -C Release`。外部 XML 修改后重新构建或将 layout.xml 复制到程序目录。将 IDE 的 XML 文件关联到生成的 layout.xsd，标签来自当前构建注册表，属性提示覆盖常用属性和注册的初始化项。完整语义校验仍由实际构建器负责。

Studio 使用独立可执行文件。仅打开可信项目，预览会加载布局指定的资源。编辑停止约 280 ms 后刷新。外部 XML 和可选的 `--theme theme.xml` 每 500 ms 检查一次。存在未保存的编辑时保留编辑器内容，Studio 不回写源文件。语法错误或属性错误会保留上一次可用预览。Ctrl 或 Command 加 R 更新预览，加 Shift 和 I 切换组件树。

稳定的 ID 和相同控件类型用于恢复输入内容、选区、勾选状态、滑块数值、组合框选择和滚动位置。显式修改初始属性时以新声明为准。密码、正在输入的组合文本、撤销历史、弹窗、原生 WebView 会话和任意业务对象不做快照。自定义动作只显示事件名称，预览不会自动执行应用代码。用应用自己的工厂验证私有标签。

滑块拖动期间按 Esc 恢复按下前的值。下拉选项和菜单使用整行命中区域，高亮之间留出 3 个逻辑像素。长列表隐藏滚动条，仍支持滚轮滚动。组合框支持方向键、Home 和 End 定位、Enter 确认以及 Esc 取消。自定义组合框的悬停颜色使用 `popup-hover-color`，键盘高亮使用 `popup-highlight`。`popup-gap` 控制触发器与浮窗之间的距离。

## 让辅助技术识别数值控件

给没有文字的控件设置简短的 `accessibility-label`，说明它控制或展示的对象。数值由控件提供，不必重复写入名称。

下拉框的名称用于描述用途，当前选项作为只读值单独提供。展开和收起不会提交临时高亮的选项。虚拟列表可用 `SetAccessibleRows` 提供行名和激活回调，屏幕外的行也能按索引访问。

位图、GIF、SVG、Lottie 和静态画布仅在设置说明后作为图片公开。独立滚动条需要名称和可滚动范围，位置按实际可滚动距离归一化。内嵌滚动条默认不单独播报。

`ui_gallery --check` 在浅色、深色主题下检查 73 个示例的可访问名称和可见范围。两个纯布局示例 Element 和 ElementGroup 允许没有独立语义节点。

`ui_gallery --component GridView --locale zh-CN` 展示[虚拟网格](component-api.md#虚拟网格)与具名条目模板。选中素材，切换紧凑和大图，再调整窗宽、跨屏或改变系统显示缩放。核对选区、可见项、末行空白与点击命中。精简构建可选 `--ui_views=grid_view`，自动引入列表和文本控件。

`ui_gallery --component TreeTableView --locale zh-CN` 展示[虚拟树表](component-api.md#虚拟树表)。可按同级排序，展开和折叠目录，双击重命名。示例只允许修改名称。精简构建选择 `--ui_views=tree_table_view` 会同时引入树、表格及其依赖。

`ui_gallery --component TableView --locale zh-CN` 展示列宽拖动、冻结、按列排序、筛选与原位编辑。参见[虚拟表格](component-api.md#虚拟表格)。当前辅助技术按虚拟行访问，名称包含当前列标题与单元格文本。独立表头、行列关系和跨列读屏导航仍待实现与实测。

`ui_gallery --component Models --locale zh-CN` 提供百万行的按需读取、选中、拖放重排和撤销重做。可对照[共享数据与命令示例](component-api.md#共享数据选择命令与拖放)。

```xml
<Column gap="12">
  <Slider accessibility-label="音量" value="0.45" height="26"/>
  <ProgressBar accessibility-label="下载进度" value="0.62" height="12"/>
</Column>
```

共享语义层用 0 到 1 表示数值。滑块允许辅助技术调整，触发与鼠标拖动相同的值变更回调。进度条只读。禁用、移出视口或已从组件树移除的滑块会拒绝写入。键盘方向键调整 0.01，按住 Shift 时调整 0.1，Home 和 End 移到两端。

`AccessibilityNode::enabled_` 表示控件是否启用，`focusable_` 表示能否接收键盘焦点。例如标题栏按钮可响应辅助技术的激活操作，同时保持原输入框的焦点。非激活工具窗拒绝辅助技术的焦点请求。

Windows 通过 UI Automation RangeValue 公开数值，macOS 通过 AppKit 公开数值及滑块增减操作。Linux 目前只有共享语义层，尚未提供原生 AT-SPI 适配。

## 在组件窗口排查卡顿

运行 `ui_gallery --metrics`，或在右侧打开 Frame metrics。加上 `--cpu` 可对照 CPU 路径。面板只在有提交时采样，约每半秒更新一次。FPS 仅统计显示时钟驱动的连续提交，缺少连续样本时显示 No cadence。额外的窗口缩放重绘不会抬高 FPS。

| 指标 | 观察内容 |
| --- | --- |
| Peak gap | 相邻两次显示时钟驱动的提交之间最长间隔 |
| Gap breakdown | 将最长间隔拆成下方五段。每段只计入上次提交之后的时间 |
| Before request | 上一帧提交后，到程序请求下一次刷新之间的时间 |
| Tick wait | 等待刷新信号。没有后台时间戳时包含消息送达耗时 |
| Delivery | 后台线程收到刷新信号到 UI 线程收到通知的时间。缺少后台时间戳时显示 N/A |
| UI to draw | UI 线程收到通知到开始获取绘制表面之间的时间 |
| Draw + submit | 同一次最长间隔内，最后一帧获取画布、绘制和提交的总耗时 |
| Peak acquire | 准备画布和确认窗口尺寸的最长耗时 |
| Peak submit | 绘制完成到后端接受画面的最长耗时 |
| Resize frames | 采样期间包含尺寸或缩放比例变更的提交次数 |
| Tile backing | 当前帧参与绘制的图块缓存所持有的名义像素字节数，含保留的屏外图块 |
| Recycled tiles | 本帧因滚动或网格变化而复用并重新绘制的图块画布数量 |

独立的获取和提交峰值可能来自不同帧。要检查同一次停顿，运行 `ui_stability_tests --native gpu --seconds 30 --strict`，查看 `Worst interval exclusive ms`。后台等待与前一帧提交重叠的部分会被排除。缩放可能与等待或绘制同时发生，单独统计的 `SetClientSize` 和 `resize work` 不应再加到总时间中。把 `gpu` 换成 `cpu` 可在同一负载下对照。应用提交时间不代表显示器实际呈现时间。

## 控制图块缓存占用

对于只显示局部的大型 256 像素图块网格，滚动需要新画布时优先保留当前可见区域和最近访问的图块。每个此类网格按 32 块或两倍可见块数中较大者估算容量。尺寸相同的旧画布可直接清空复用。小块脏区更新命中已有画布时不会触发淘汰。完整可见网格仍可保留全部可见内容。

调整窗口尺寸、缩放或改变亚像素位置时，新网格会从旧网格取回设备、像素格式、色彩空间和物理尺寸均匹配的画布。旧像素全部清空，按新坐标重新绘制。右边、底边和角落的非整块画布单独匹配。

在 CPU 上，已复用过的 4 至 12 块粗网格整页更新时，如果所有图块都可见，渲染器会参考上一次录制的指令密度。密集场景可一次绘制到临时画布，再将像素分配给各个图块，避免反复回放同一批指令。该画布每次最多占用 3 MiB 像素内存，绘制结束后释放，分配失败时回退到录制路径。局部更新和 GPU 绘制不使用这块临时画布。

用 `ui_tests --benchmark-tiles` 查看缓存命中、连续变化、整页重绘和局部更新的 CPU 耗时。对比 `Full refresh` 各档数据可检查稀疏和密集场景的成本。它们不包含原生窗口提交和屏幕呈现时间。

隐藏元素或切换到其他页面时，退出显示的子树会释放图块。窗口关闭或成功执行 `WindowFrameAction::HIDE` 时也会释放。Windows 和 macOS 在最小化时释放，X11 在取消映射时释放。Wayland 在应用发出最小化请求时释放，合成器决定最终窗口状态。

应用可以在 UI 线程调用 `window->ReleaseTileCaches()`，或用 `element->ReleaseTileCaches()` 单独释放某个子树。正在绘制的缓存会在本次绘制结束时释放。返回的名义字节数只统计当场释放的画布。释放操作不会禁用缓存或主动请求重绘，下次绘制按需重建。

图块字节数按每像素 4 字节统计，不包含驱动对齐、外部快照或 Skia 资源池。面板的 GPU cache 是独立的 Skia 统计，两者可能重叠。

## 按应用选择控件

在原有的 Xmake 配置命令中加入 `--ui_views=check_box,text_field` 即可构建快速示例。构建系统会自动加入 Button、Label 和 ScrollBar。选项使用 [xmake.config.lua](xmake.config.lua) 中的名称，未设置时沿用完整配置。已缓存选项时可用 `--ui_views=` 恢复默认。为不同配置分别设置 `XMAKE_CONFIGDIR` 和构建输出目录，可避免重复构建。

可选功能也要列入配置。例如使用位图和 SVG 图标、输入框右键菜单、滑块和浏览器的项目可以设置 `--ui_views=check_box,text_field,image,svg,menu_window,slider,web_view`。浏览器仍需平台对应 SDK 和运行环境。按需构建只注册选中的控件和必要依赖，运行时加载的 XML 和自定义模板也应纳入清单。使用完整配置运行全组件调试台。

在仓库根目录执行下列命令，安装目标使用新目录，避免误计旧文件。

```sh
xmake build ui_quick_start
xmake build ui_layout_tests
xmake install -o outputs/quick-app ui_quick_start
python -B benchmark/ui/tests/quick-package.py outputs/quick-app --report outputs/quick-app.json
```

脚本在临时工作目录验证安装版 C++ 和 XML，按整个安装目录的未压缩字节数验收，默认上限 10,000,000 字节。Windows 启用 WebView2 时追加 `--require-webview2` 检查加载器。依赖预装的系统组件、动态 CRT 或 WebView2 Runtime 时，需在发布说明中列明。若随应用分发运行库，也应放入安装目录重新计量。

在对应的构建产物目录分别运行 `ui_layout_tests --native cpu` 和 `ui_layout_tests --native gpu` 检查窗口及输入交互。选中 Button 和 WebView 后可单独构建 `ui_webview_tests`，无需启用其他组件。默认使用 GPU，可传入 `--cpu`，Linux 可指定 `x11` 或 `wayland`，Windows 可单独指定 `layered` 或 `layered-gpu`。

## 发布门槛

参考 [候选版本验收](commercial-checks.md)。Windows 原生 D3D12 的 Skia 打包配置和性能对比见 [构建说明](tools/skia/README.md)。
