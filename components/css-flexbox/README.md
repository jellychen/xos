# css-flexbox

独立的 C++20 Flexbox 布局库，使用带有本项目布局优化的 Yoga 3.2.1。应用可以通过 `<yoga/Yoga.h>` 使用现有 Yoga API。源码位于 `yoga/`，库目标名保留为 `flexbox-layouter`。[MIT 许可证](yoga/LICENSE)

从仓库根目录单独构建和安装。

```sh
xmake f -P components/css-flexbox -m release
xmake build -P components/css-flexbox flexbox-layouter
xmake install -P components/css-flexbox -o /path/to/sdk flexbox-layouter
```

也可以从仓库根入口配置 `xmake f --flexbox_layouter_only=y -m release`。同一 xmake 项目中的调用方添加 `add_deps("flexbox-layouter")`，即可获得头文件搜索路径和静态库链接依赖。
