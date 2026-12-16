# 组件开发接口与事件

## 从 XML 接入 C++

每个已注册的标签都可用 `ViewFactory::Create(tag)` 创建，也可写在 XML 中。用 `ViewFactory::GetRegisteredTags()` 可以取得当前构建实际启用的标签，包括别名和自定义注册。两种入口使用同一个 C++ 类型。XML 的普通组件属性最终交给该类型的 `SetAttribute(name, value)`。XML 加载器还负责主题、国际化、相对资源路径和部分属性的初始化顺序。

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
| Element / View | opacity、width | SetOpacity、RequestFocus | 通用事件；自定义 EmitEvent |
| ElementGroup / ViewGroup / Flex / LinearLayout / RadioGroup | 子节点、gap、padding | AddChild、InsertChild、RemoveChild、FindViewById | 捕获和冒泡后代事件 |
| Label / TextView | text、text-overflow、link-target | SetText、设置字体及链接 | link-activated、link-open-failed |
| Button / ImageButton | text、svg-icon-src、icon-size | SetIconView、SetOnClick | click |
| CheckBox | checked | SetChecked、SetOnCheckedChanged | checked-changed |
| RadioButton | group、checked | SetChecked、切换同组选择 | checked-changed |
| Switch | checked | SetChecked、SetToggleAnimationEnabled | checked-changed |
| TextField / EditText | text、placeholder、input-type、multiline | SetText、SetCaretWidth、SetSelection | text-changed、submit |
| Slider / SeekBar | value | SetValue、SetOnValueChanged | drag-started、value-changed、drag-ended |
| ProgressBar | value | SetValue、GetValue | value-changed |
| ActivityIndicator | running、color | SetRunning、IsRunning | running-changed |
| Divider | orientation | SetAttribute | 通用事件 |
| SpinBox / DoubleSpinBox | range、step、value；小数精度 decimals | SetValue、GetValue | value-changed |
| ComboBox | items、selected-index、popup-row-height | SetItems、SetSelectedIndex、OpenOptions | selection-changed |
| CalendarView | date、minimum-date、disabled-dates | SetDate、SetRange、SetDisabledDates | date-changed、date-selected |
| DatePicker / DateRangePicker | date 或 date-range、placeholder | 设置选择，打开或关闭日历 | click、clear、date-changed、date-input-invalid；区间模式使用 date-range-changed、date-range-input-invalid |
| ImageView | src、object-fit | LoadFile、SetImage | 通用事件；加载结果由调用方检查 |
| SvgView | src、svg、content-fit | LoadFile、SetSvg | 通用事件；加载结果由调用方检查 |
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

| 服务 | 打开与控制 | XML 如何参与 |
| --- | --- | --- |
| Popup | Open、OpenToolWindow、Resize、Close | XML 定义锚点和内容，由应用动作打开 |
| Dialog | Dialog::Open，传入 owner 和内容树 | BuildLayoutXml 可构建内容，宿主打开模态窗口 |
| MenuWindow | MenuWindow::Open，传入菜单项、动作和锚点 | 按钮或 context-menu 动作打开，菜单模型由 C++ 提供 |
| MessageBox | Show 和完成回调，区分选择与取消 | XML 绑定应用动作，动作设置选项并接收结果 |
| ColorPickerWindow | Open，预览和完成回调 | XML 绑定应用动作，动作提供初值和回调 |
| FilePickerWindow | Open / OpenFiles，完成回调返回路径 | XML 绑定应用动作，动作提供筛选条件与回调 |

这六项有独立窗口生命周期，当前没有对应的独立布局标签。应用还可用 OpenLayoutWindow 从 XML 文件构建普通窗口内容。列表行工厂、树数据源、SkCanvas 绘制、3D 场景和异步结果均可从具名控制器接入；XML 不内嵌可执行代码。
