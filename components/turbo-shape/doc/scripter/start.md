# scripter 调用示例

[注册方式与脚本接口](../../scripter/README.md)

开启 `--turbo_shape_scripter=y` 后用宿主解释器运行建模脚本。生成边长为 2 的立方体，在 C++ 端核对体积和闭合状态。

```cpp
#include <scripter/scripter.h>
#include <surface/mesh.h>

#include <cmath>
#include <memory>

bool ExampleScripter() {
    XOS::Python::Interpreter vm;
    XOS::TS::Scripter::Bind(vm);
    vm.Run(R"py(
from turbo_shape import convert, soup, surface
model = convert.soup_to_surface(soup.cube(2))
volume = surface.volume(model)
)py");
    auto model = vm.Get<std::shared_ptr<XOS::TS::Surface::Mesh>>("model");
    return model && model->IsManifoldSurface(true) && std::abs(vm.Get<double>("volume") - 8) < 1e-5;
}
```
