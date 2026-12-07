# Ant Design 组件验收清单

基线采用 Ant Design 6.7.2 的 71 个有效目录条目。每项核对桌面端可观察的行为、公开 C++ 与 XML 接口、主题属性和回归覆盖。状态以对应条目中已验证的能力为准。 [Ant Design 组件目录](https://ant.design/components/overview/)

## 优先验收的组件

- **Calendar** 已实现月视图、闰日与跨月、日期范围、单日禁选、键盘与指针、首列星期、日期本地化、主题色及运行时尺寸调整。待覆盖年视图、自定义日期单元格及按规则禁选。 [Calendar](https://ant.design/components/calendar/)
- **DatePicker** 已实现同窗日历弹层、单日期和闭合日期区间选择、ISO 编辑、粘贴、撤销重做、校验、清除、只用日历的输入模式、焦点恢复及主题。区间模式使用单个可编辑栏与单月弹层。待覆盖双输入栏与双月面板、开放端点、可指定的输入格式、预设、时间组合、多选及周、月、季度、年模式。 [DatePicker](https://ant.design/components/date-picker/)
- **TimePicker** 待覆盖时分秒、12 与 24 小时显示、步长、禁用时段、输入与区间选择。 [TimePicker](https://ant.design/components/time-picker/)
- **Select、AutoComplete** 复用虚拟单选列表和输入框。待覆盖可编辑搜索、分组、多选、标签、远程候选、IME 组合与键盘导航。 [Select](https://ant.design/components/select/) · [AutoComplete](https://ant.design/components/auto-complete/)
- **Form** 待覆盖字段绑定、同步与异步校验、依赖字段、动态字段、提交重置和错误焦点。 [Form](https://ant.design/components/form/)
- **Table、Tree、TreeSelect** 复用现有虚拟行模型。待覆盖列模型、冻结、排序筛选、单元格编辑、树展开、级联选择及懒加载。性能验收沿用 5 万条数据和连续更新的场景。 [Table](https://ant.design/components/table/) · [Tree](https://ant.design/components/tree/) · [TreeSelect](https://ant.design/components/tree-select/)
- **Menu、Dropdown、Tooltip** 复用锚定弹层，验收菜单分组和级联、快捷键、上下文触发、悬浮和焦点触发、延迟关闭及焦点恢复。 [Menu](https://ant.design/components/menu/) · [Dropdown](https://ant.design/components/dropdown/) · [Tooltip](https://ant.design/components/tooltip/)

## 其余目录条目

- **通用**　Button 已有基础按钮。FloatButton、Icon 可用已有控件组合。Typography 有 Label 基础，富文本行为待覆盖。
- **布局**　Divider、Flex 已有核心用途。Layout 和 Space 可由 Yoga 布局组合。Splitter 已有 SplitView，折叠与边界行为待覆盖。Grid、Masonry 待实现。
- **导航**　Tabs 已有 TabView。Anchor、Breadcrumb、Steps 可组合。Pagination 待实现。
- **数据录入**　Input、Radio、Switch 已有核心用途。Checkbox、InputNumber、Slider 有基础控件，分组、数字本地化及范围模式各有缺口。Cascader、ColorPicker、Mentions、Rate、Transfer、Upload 待实现。
- **数据展示**　Avatar、Badge、Card、Collapse、Descriptions、Empty、Segmented、Statistic、Tag、Timeline 可组合。Image、Listy、Popover 有基础控件，放大预览、分组吸顶或通用触发仍待覆盖。Carousel、QRCode、Tour 待实现。
- **反馈**　Spin 已有 ActivityIndicator。Alert、Popconfirm、Result、Skeleton、Watermark 可组合。Modal 有 Dialog 与 MessageBox，Progress 有线性进度。Drawer、Message、Notification 待实现。
- **其他**　BorderBeam 可用自绘和动画组合。ConfigProvider 已有主题和多语言加载，子树配置与同步更新待覆盖。Affix、App 待实现。

## 验收方式

- 交互通过现有 DOM 事件路由，验证键盘、指针、焦点、禁用和运行时改动。需要录入的控件同时验证 IME、粘贴及撤销。
- 外观用语义化属性配置。使用不同主题覆盖状态色、文字、间距、尺寸、圆角和边框，以及必要的图标和内容插槽。验收运行中更改宽高、父容器约束和弹层尺寸后的布局与命中。
- 影响原生窗口、桌面输入或系统弹窗的功能分别验证 AppKit、Win32、X11 和 Wayland。大量数据的控件复用虚拟化及现有帧提交、输入响应和内存基准。
- 月历和日期输入回归位于 `CheckCalendars()`、`CheckEditableDatePicker()` 和 `CheckDateRangePicker()`。动态尺寸回归位于 `CheckLayoutDirtiness()` 和 `CheckComboBox()`。交互样例在 [calendar.xml](samples/design/calendar.xml) 和 [calendar-theme.xml](samples/design/calendar-theme.xml)。测试目录使用 [run-clean.py](../run-clean.py) 回收编译产物。
