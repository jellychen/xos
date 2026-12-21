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
- `.On("click", "preview")` 和 `.OnClick("preview")` 对应 `on-click="preview"`。C++ 还可以直接传入回调。XML 用名字引用应用注册的动作，或通过 `LayoutOptions::on_event_` 分发。缺少动作且没有分发器时，构建失败。控制器和模型通过 `.Controller("名字")` 或 `bind-controller` 接入。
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

## 逐组件对照

下表列出组件特有的常用属性、操作和通知。各行还共享 Element 的尺寸、布局、可见性、透明度、主题状态、变换和事件接口。“通用事件”指适用的指针、焦点、键盘等事件；纯展示节点无需模拟值变化。操作栏中的命令可从 XML 绑定的应用动作调用。

| 组件及 XML 别名 | XML 配置示例 | C++ 操作或运行时资源 | 可监听的特有事件示例 |
| --- | --- | --- | --- |
| Element / View | opacity、width、height、layer-blur、layer-blend-mode、clip-path | SetLayout、SetSize、SetBackgroundFills、SetOutlineStrokes、RequestFocus | Subscribe、EmitEvent |
| ElementGroup / ViewGroup / Flex / Column / Row / LinearLayout / RadioGroup | 子节点、gap、padding | AddChild、InsertChild、RemoveChild、FindViewById | 捕获和冒泡后代事件 |
| Label / TextView / Text | text、text-overflow、link-target | SetText、设置字体及链接 | link-activated、link-open-failed |
| Button / ImageButton | text、svg-icon-src、icon-size | SetIconView、SetOnClick | click |
| CheckBox | checked | SetChecked、SetOnCheckedChanged | checked-changed |
| RadioButton | group、checked | SetChecked、切换同组选择 | checked-changed |
| Switch | checked | SetChecked、SetToggleAnimationEnabled | checked-changed |
| TextField / EditText / Input / Password | text、placeholder、input-type、multiline | SetText、SetCaretWidth、SetSelection | text-changed、submit |
| Slider / SeekBar | value | SetValue、SetOnValueChanged | drag-started、value-changed、drag-ended |
| ProgressBar | value | SetValue、GetValue | value-changed |
| ActivityIndicator | running、color | SetRunning、IsRunning | running-changed |
| Divider | orientation | SetAttribute | 通用事件 |
| SpinBox / DoubleSpinBox | range、step、value；小数精度 decimals | SetValue、GetValue | value-changed |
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
| ListView / RecyclerView | row-height、scrollbar、smooth-scrolling | SetItems、SetMeasuredItems、ScrollToIndex；应用提供行工厂 | scroll-changed；行内操作可冒泡 |
| TreeView / tree-view | row-height、indent、multi-select、drag-enabled、图标 | SetNodes、InsertNodes、SetExpanded、SetIconProvider、SetDropFilter | selection-changed、selection-set-changed、node-activated、node-expanded、node-collapsed、节点移动及搜索事件 |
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

## 原生窗口与弹层

使用 `UI::Window("工具").Glass()` 请求平台原生材质。根节点上的 `window-backdrop="window"` 等价。`GetBackdropState()` 可检查请求、提供者、透明通道和回退状态。详见[系统窗体材质](README.md#系统窗体材质)。


| 服务 | 打开与控制 | XML 如何参与 |
| --- | --- | --- |
| Popup | Open、OpenToolWindow、Resize、Close | XML 定义锚点和内容，由应用动作打开 |
| Dialog | Dialog::Open，传入 owner 和内容树 | BuildLayoutXml 可构建内容，宿主打开模态窗口 |
| MenuWindow | MenuWindow::Open，传入菜单项、动作和锚点 | 按钮或 context-menu 动作打开，菜单模型由 C++ 提供 |
| MessageBox | Show 和完成回调，区分选择与取消 | XML 绑定应用动作，动作设置选项并接收结果 |
| ColorPickerWindow | Open，预览和完成回调 | XML 绑定应用动作，动作提供初值和回调 |
| FilePickerWindow | Open / OpenFiles，完成回调返回路径 | XML 绑定应用动作，动作提供筛选条件与回调 |

这六项有独立窗口生命周期，当前没有对应的独立布局标签。应用还可用 OpenLayoutWindow 从 XML 文件构建普通窗口内容。列表行工厂、树数据源、SkCanvas 绘制、3D 场景和异步结果均可从具名控制器接入；XML 不内嵌可执行代码。
