# GLSL AST Inspector

将现有 IR 根节点导出为单个可离线打开的 HTML 文件。左侧显示源码，右侧的 Canvas 按孩子顺序绘制语法树。点击行号会定位到该行最具体的节点，点击代码会按列定位。点击节点会高亮其源码范围，点击节点右侧的按钮可折叠或展开子树。拖动画布可平移，滚轮以指针为中心缩放，触屏支持双指缩放。点击 Fit 可适配当前展开的节点。聚焦画布后，方向键导航，Enter 跳到源码，+ / − 缩放，0 适配视图。

```sh
xmake build glsl-asti
xmake run glsl-asti shader.vert /path/to/report.html
```

CLI 按常见文件扩展名选择 shader stage。未识别的扩展名默认使用 vertex。编译失败时会输出诊断。导出会创建目标的父目录，并覆盖同名 HTML 文件。

从 C++ 调用时，目标依赖 `glsl-ast-inspector`。在拥有 AST 的编译器或 arena 仍有效时调用：

```cpp
#include "asi-inspector.h"

auto error = GLSL::WriteAstInspector(
    "build/report.html", program.GetRoot(),
    compiler.GetPreprocessedSource(), "shader.vert");
```

只传根节点也可以导出。启用双向定位时，源码须是节点 `span_` 所引用的 UTF-8 文本。使用 `Compiler` 时应传入 `GetPreprocessedSource()`，因此报告会显示宏展开及 include 处理后的文本。共享节点在首次出现的位置展开，其他位置显示引用，可以通过底部按钮跳到首次出现的位置。

## 浏览器 WASM Playground

安装并激活 Emscripten SDK，准备 Python 3.9+、xmake、Node.js 和 npm，然后生成交互页：

```sh
python3 compiler/ast-inspector/asi-build-playground.py --output build/asi-playground/index.html
```

首次构建需要从 npm 取得锁定的 CodeMirror 6 和构建依赖。已有本地缓存时可以传 `--offline`。WASM 使用独立的 xmake 配置目录，不会改变原生构建的平台。需要指定 SDK 时传入 `--emsdk /path/to/emsdk`。

生成的 HTML 内嵌编辑器、运行脚本和 Base64 WASM，可以直接用浏览器打开。页面加载时编译示例。修改 GLSL 后点 **Compile**，或按 Ctrl／⌘ + Enter。失败时会显示诊断，并保留上次成功的 AST。切换到 **Preprocessed** 可检查实际编译输入，宏展开后无法精确对应到编辑稿的节点会在此定位。浏览器版支持单份 shader 输入，不读取本地 include 文件。

每次编译后会显式运行 `Program` 的语义检查和链接检查。单阶段模式检查入口、函数定义和调用等整份 shader 的约束。开启 **Link stages** 后，Vertex 和 Fragment 各有独立的编辑内容，通过阶段下拉菜单切换。点击 **Compile & link** 检查两阶段的输入输出接口，包括名称或 location 匹配及类型一致性。语义或链接失败时，可继续查看已经解析出的 AST。

编辑区内 Tab 补到下一个四列缩进位。有选区时，Tab 和 Shift+Tab 分别缩进和反向缩进选中的行。要用键盘离开编辑器，可先按 Esc，再按 Tab。
