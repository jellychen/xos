// The owner stays mounted while each native modal handles its own focus.
const Make = UI.CreateElement;
const examples = [
    {kind: "info", title: "更新可用", message: "新版本已就绪，重启后生效。",
        primary: "立即重启", cancel: "稍后", dark: false},
    {kind: "success", title: "导出完成", message: "文件已保存到下载文件夹。",
        primary: "打开文件夹", cancel: "完成", dark: true},
    {kind: "warning", title: "保存更改吗？", message: "关闭前是否保存对场景的更改？",
        primary: "保存", cancel: "取消", alternative: "不保存", dark: false},
    {kind: "danger", title: "永久删除？", message: "所选的 3 个文件将无法恢复。",
        primary: "删除", cancel: "取消", dark: true}
];

const page = Make("Column", {padding: 28, gap: 14, background: "#f5f6fa"});
const status = Make("Label", {text: "选择一种提示，试试键盘和鼠标操作", "font-size": 14,
    "text-color": "#525a6a"});
page.Append(Make("Label", {text: "模态提示", "font-size": 22, "font-weight": 650,
    "text-color": "#171923"}), status);

function Show(options) {
    UI.Alert(options, choice => {
        status.SetText(options.title + "    ·    已选择 " + (options[choice] || "取消"));
    });
}

const names = ["信息", "成功", "确认", "危险操作"];
const colors = ["#1565db", "#087f69", "#a96205", "#cd3445"];
examples.forEach((options, i) => {
    const button = Make("Button", {
        text: names[i] + "    ·    " + options.title, height: 42, "corner-radius": 9,
        "font-size": 14, "button-color": "#ffffff", "text-color": colors[i],
        "border-width": "1px", "border-color": "#d6d9e1", "hover-background": "#edf3ff",
        "pressed-color": "#dde9fb", raised: false
    });
    button.On("click", () => Show(options));
    page.AppendChild(button);
});
UI.OpenWindow(page, {title: "XOS UI  /  Alert", width: 520, height: 368,
    resizable: false, maximizable: false, anchor: "center"});
Show(examples[2]);
