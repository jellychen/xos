# flexbox-layouter

独立的 C++20 Flexbox 布局库，使用带有本项目布局优化的 Yoga 3.2.1。应用可以通过 `<yoga/Yoga.h>` 使用现有 Yoga API。构建前从完整工作副本将 Yoga 源码复制到 `yoga/`。[MIT 许可证](yoga/LICENSE)

从仓库根目录单独构建和安装。

```sh
xmake f -P components/flexbox-layouter -m release
xmake build -P components/flexbox-layouter flexbox-layouter
xmake install -P components/flexbox-layouter -o /path/to/sdk flexbox-layouter
```

也可以从仓库根入口配置 `xmake f --flexbox_layouter_only=y -m release`。同一 xmake 项目中的调用方添加 `add_deps("flexbox-layouter")`，即可获得头文件搜索路径和静态库链接依赖。
