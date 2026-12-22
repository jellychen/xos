# 用 JavaScript 构建原生界面

桌面宿主显式创建 `Session`，脚本通过 `UI` 操作原生 `Element`。XML 和手动 DOM 使用同一份组件注册表、布局引擎和事件系统。可以在同一棵树里混用两种写法。

绑定全部由 C++ 向 `components/interpreter` 注册。初始化不加载或求值任何引导脚本。宿主只需执行应用自己的 JS。

唯一全局入口是 `UI`。函数、实例方法和类使用 PascalCase。属性、选项字段和事件载荷保留小驼峰写法。旧脚本中的 `ui.window(...)` 请改为 `UI.OpenWindow(...)`，返回值是 `UI.Window` 实例，根元素通过 `window.root` 或 `UI.root` 获取。`UI.Element`、`UI.Animation`、`UI.Window`、`UI.ViewEvent` 供 `instanceof` 检查，实例由原生宿主创建。

## 模态 Alert

在已打开的窗口中调用 `UI.Alert("保存成功")` 即可显示单按钮提示。需要用户决定时可以传配置对象和回调。

```js
const window = UI.OpenWindow(UI.CreateElement("Column"), {title: "编辑器"});
UI.Alert({
    kind: "warning", title: "保存更改吗？", message: "关闭前是否保存对场景的更改？",
    primary: "保存", cancel: "取消", alternative: "不保存"
}, choice => {
    if (choice === "primary") window.SetTitle("已选择保存");
    if (choice === "alternative") UI.Close();
});
```

`kind` 可选 `info`、`success`、`warning` 或 `danger`。默认跟随父窗口外观，可传 `dark` 覆盖。危险操作始终提供取消按钮并默认聚焦它。Esc、系统关闭或 `UI.DismissAlert()` 返回 `cancel`。父窗口恢复输入后才执行一次回调。调用立即返回是否成功打开，已有模态窗口时返回 `false`。宿主销毁时丢弃未执行的回调。

C++ 通过 `#include "view/x/alert.h"` 使用 `XOS::UI::Alert::Show(app, owner, "保存成功")`。传入 `AlertOptions` 和接收 `Alert::Result` 的回调可以处理多按钮选择。单独裁剪时启用 `--ui_views=alert` 会带入按钮、对话框、滚动视图和 SVG。运行 `xmake run ui_js benchmark/ui/samples/script/alert.js` 可体验四种场景。

## 窗口和元素

```js
const title = UI.CreateElement("Label", {text: "工作区", height: 42});
title.SetWindowDrag(true);
const panel = UI.CreateElement("Column", {}, title);
const win = UI.OpenWindow(panel, {
    title: "工作区", width: 800, height: 540, anchor: "center",
    renderMode: "gpu", customTitleBar: true, maximizable: false
});
panel.On("window-enter", () => title.SetText("指针已进入"));
panel.On("window-leave", () => title.SetText("工作区"));
win.SetClientSize(900, 600);
```

创建时可用 `UI.OpenWindow(panel, {role: "tool", focusable: false})` 打开不抢焦点的工具窗口。默认角色是 `"normal"`，用 `win.GetRole()` 读取。旧写法 `toolWindow: true` 仍可用，两个选项冲突时会抛出异常。Alert 和原生下拉菜单自动使用工具角色。系统不支持隐藏独立任务栏项时保留桌面默认行为。

- `UI.GetWindow()` 和已挂载元素的 `GetWindow()` 返回同一对象。可调用 `GetMetrics()`、`Place("topRight")`、`Minimize()`、`Maximize()`、`Restore()`、`AllowsFrameAction("close")`、`RequestClose()`。根元素上的 `window-close-request` 事件允许通过 `PreventDefault()` 阻止关闭。关闭后的旧窗口只能用 `IsClosed()` 查询状态。
- 元素支持 `GetChildCount()`、`GetChildAt(i)`、`MoveChild(from, to)`、`RemoveChild(child)`、`SetPhysicalBorder(1, 0xffd6d9e1)` 等方法。直接颜色参数为 ARGB 整数，属性写法仍用十六进制字符串。
- 按钮支持 `SetBorderless(true)` 和 `SetSvgIcon(svg)`。复选框支持 `SetChecked()` 和 `IsChecked()`。滑块和数值框支持 `SetValue()` 和 `GetValue()`。输入框支持 `SetSelection()`，密码框拒绝 `GetText()`。具体控件方法会校验实际类型。其余可声明属性使用 `SetAttribute()` 或 `Set()`。

## 从 XML 创建独立组件树

两个入口都返回原生树的根元素。可以在挂载前查找、修改和监听子组件。插入后对象身份保持不变，原有事件监听仍然有效。

**JavaScript**

```js
const page = UI.CreateElement("Column");
const card = UI.FromXml('<Row><Button id="save" text="保存"/></Row>');
const save = card.QuerySelector("#save");
save.On("click", () => { save.enabled = false; });
page.AppendChild(card);
UI.OpenWindow(page);
```

**C++20** 可在未编译脚本模块时独立使用。

```cpp
#include <ui/ui.h>

namespace UI = XOS::UI::Builder;

int main() {
    std::string error;
    auto page = UI::FromXml("<Column/>", error);
    auto card = UI::FromXml(R"(<Row><Button id="save" text="保存"/></Row>)", error);
    if (!page || !card) {
        return 1;
    }
    auto save = UI::Document(card).QuerySelector("#save");
    if (!save) {
        return 1;
    }
    auto listener = save->Subscribe("click", [](XOS::UI::ViewEvent& event) {
        event.GetCurrentTarget().SetAttribute("enabled", "false");
    });
    return UI::Document(page).AppendChild(*page, card, error) ? 0 : 1;
}
```

在 C++ 中保留 `listener` 到需要监听的最后一刻。可通过 `UI::FromXml(xml, error, options)` 传入 `LayoutOptions`，指定自定义组件、主题、资源目录和具名动作。解析失败时 C++ 返回空指针并填写诊断，JS 抛出异常。直接插入已有树时会检查父节点、循环和重复 ID。

## 编译与运行

在仓库根目录为已有的桌面 UI 配置追加以下选项。保留现有的 Skia、Expat、Abseil 和平台 SDK 参数。

| 配置 | 选项 |
| --- | --- |
| 关闭，默认 | `--ui_scripter=n` |
| 内置 QuickJS | `--ui_scripter=y --interpreter_engine=quickjs --interpreter_inspector=n` |
| 本地 V8 | `--ui_scripter=y --interpreter_engine=v8 --interpreter_v8_root=<SDK> --interpreter_v8_defines=<SDK 的 ABI 宏> --interpreter_inspector=n` |

Windows 上所有静态库必须匹配同一种 MSVC 运行库。本机的 V8 SDK 使用 `/MT`，对应 `--runtimes=MT`。详见 [interpreter 的 SDK 说明](../../interpreter/README.md)。切换引擎时使用独立构建目录。

```sh
xmake build ui_js
xmake run ui_js benchmark/ui/samples/script/xml.js
xmake run ui_js benchmark/ui/samples/script/dom.js
xmake run ui_js benchmark/ui/samples/script/blender.js
xmake run ui_js benchmark/ui/samples/script/alert.js
xmake test ui_scripter_tests/script
xmake run ui_scripter_tests --windows benchmark/ui/samples/script/dom.js benchmark/ui/samples/script/xml.js benchmark/ui/samples/script/blender.js
```

应用链接 `ui_scripter` 才会继承 `XOS_UI_SCRIPTER=1` 和解释器依赖。单独链接 `ui` 不需要脚本头文件或运行库。在完整工程中，其他模块仍可独立使用解释器。

## Blender 交互画板

[blender.js](../../../benchmark/ui/samples/script/blender.js) 用 JS 组装九层 SVG，并在 `Viewport` 的 `resize` 回调中根据 `page.bounds` 等比缩放、居中。页面不加载布局 XML。图形资源来自 [Figma 示例](../../../benchmark/ui/samples/figma/README.md)，需要启用 `SvgView`、`Button` 和 `Label`。

在视图区拖动立方体，点击右上方对象树中的眼睛切换可见性。下方时间轴可以拖动定位，两个方向的播放按钮支持暂停和继续。动画通过 `SeekMs(ms)` 按毫秒定位，`element.translation` 读取当前显示位置，播放期间无需 JS 定时器。

时间轴的游标和工具栏同步显示第 1 到 250 帧。要跟随动画更新其他控件，在调用 `Animate(...)` 前注册 `element.On("animation-update", handler)`。原生属性更新后才调用监听器，`event.value` 是本次采样进度，定位时也会触发。启动时没有监听器的动画不会安装逐帧回调。只在显示数字变化时更新文本，可避免高刷新率下重复排版。

`ui_js` 以入口脚本所在目录为组件资源基准。嵌入应用可在构建前用 `session.SetResourceDirectory(directory)` 设置这个目录，互不影响各会话和工作目录。

## 宿主初始化

```cpp
#include <components/ui/backend/application.h>
#include <components/ui/scripter/session.h>

int main() {
    auto app = XOS::UI::Application::Create();
    if (!app) {
        return 1;
    }
    XOS::Interpreter::Interpreter js;
    XOS::UI::Scripter::Session session(js, app.get());
    js.RunFile("app.js");
    if (session.Root()) {
        app->Run();
    }
}
```

在 UI 线程创建、调用和销毁这些对象。每个新解释器上下文注册一次，先销毁会话，再销毁解释器和应用。一个会话同时管理一个脚本窗口。需要独立窗口时可用 `js.CreateContext()` 创建另一个上下文并单独注册。宿主不传 `Application` 时仍可用 `UI.Mount` 构建树，或用 `session.Mount(root)` 接入原生树。

## XML 建窗

```js
UI.Action("save", () => {
    UI.Get("#status").textContent = "已保存";
});
UI.OpenWindow(`
    <Column padding="24" gap="12">
        <Text id="status" text="尚未保存"/>
        <Button text="保存" on-click="save"/>
    </Column>
`, {title: "编辑器", width: 460, height: 260});
```

`UI.Xml` 是 `UI.FromXml` 的兼容别名。`UI.Mount(xmlOrElement)` 替换当前内容，构建失败会保留旧树。`UI.OpenWindow(xmlOrElement, options)` 创建桌面窗口，`UI.Close()` 请求关闭。XML 的 `on-click` 等属性引用动作名，不执行内联代码。动作在会话内共享，通过 `UI.RemoveAction(name)` 删除。

## 手动组装 DOM

```js
const Make = UI.CreateElement;
const panel = Make("Column", {padding: 24, gap: 12});
const status = panel.AppendChild(Make("Text", {id: "status", text: "等待操作"}));
const save = Make("Button", {text: "保存"});
panel.Append(save, UI.FromXml('<Text text="本地文档"/>'));
const Off = save.On("click", event => {
    status.Set({text: "已保存", opacity: 0.6});
    status.Animate("opacity(1) duration(180) ease(out)");
    event.currentTarget.enabled = false;
    Off();
});
UI.OpenWindow(panel, {title: "编辑器", width: 460, height: 260});
```

- `UI.Get("#status")` 和 `panel.QuerySelector("#status")` 仅按 ID 查找，可省略 `#`。不存在时返回 `null`。手动组装时请保持 ID 唯一。
- `SetAttribute(name, value)`、`Set({...})` 使用原生控件的 XML 属性名和取值格式。批量设置按顺序生效。可读写 `id`、`visible`、`enabled`，可写 `textContent`。调用 `Focus()` 请求焦点。
- `On(type, handler, phase)` 返回解绑函数，默认阶段为 `target`，也支持 `capture` 和 `bubble`。创建时也可传 `{on: {click: handler}}`。事件包含 `type`、`phase`、`target`、`currentTarget` 和 `value`。指针值含坐标和滚动量，拖放值含路径，导航值含 URL 和错误。原生无载荷时返回 `null`。
- 在同步回调内调用 `PreventDefault()`、`StopPropagation()` 或 `StopImmediatePropagation()`。返回 `false` 也能阻止默认行为。回调异常交给 `session.OnError(...)`，默认输出到标准错误流。
- `Animate(...)` 使用原生调度器，返回支持 `Pause()`、`Resume()`、`Seek(0.5)`、`Restart()`、`Stop()`、`Complete()` 和 `IsPaused()` 的句柄。

## 持有和释放

同一上下文中存活的同一原生元素共享 JS 包装，重复查询满足 `===`。C++ 用 `session.Expose("button", button)` 发布已有元素，用 `session.Resolve(js.GetGlobalObject("button"))` 取回同一实例。跨会话解析会报错。通过 `session.Factory().Register<MyControl>("MyControl")` 注册本地组件时包含 `components/ui/builder/view-factory.h`。

会话持有当前树和注册的回调，原生监听器只捕获弱会话引用和令牌。JS 包装持有元素，身份缓存只保留弱引用。`Remove()` 从父节点移除子树并解绑由 `On` 注册的监听，保留的节点可重新插入。放弃未挂载的树时调用 `Dispose()`，尤其是回调捕获了自身的情况。替换根、关闭脚本窗口或结束会话会清理相应订阅并使旧包装失效。由 C++ 直接移除节点时，宿主应先解绑监听或在移除后显式释放分离的树。

脚本可以调用宿主暴露的能力和原生组件。示例宿主用于受信任的本地应用脚本。
