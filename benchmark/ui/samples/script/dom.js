const Create = UI.CreateElement;
const title = Create("Text", {id: "status", text: "Ready", "font-size": 20});
const add = Create("Button", {id: "add", text: "Add one"});
const reset = Create("Button", {id: "reset", text: "Reset", enabled: false});
const row = Create("Row", {gap: 10});
row.AppendChild(add);
row.AppendChild(reset);

let count = 0;
function Update(next) {
    count = next;
    title.textContent = "Count: " + count;
    reset.enabled = count !== 0;
    title.SetAttribute("opacity", 0.55);
    title.Animate("opacity(1) duration(180) ease(out)");
}
add.On("click", () => Update(count + 1));
reset.On("click", () => Update(0));

const panel = Create("Column", {padding: 24, gap: 16});
panel.Append(title, row);
UI.OpenWindow(panel, {title: "XOS  /  JavaScript DOM", width: 420, height: 200});
