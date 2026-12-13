"""Build a local, offline scene browser for the r187 four-backend comparison."""

import argparse
import json
from pathlib import Path


PAGE = """<!doctype html>
<html lang="zh-CN">
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Nerion · Three.js r187 四端对照</title>
<style>
*{box-sizing:border-box}
:root{color-scheme:dark;--bg:#101318;--border:#323943;--text:#e9eef6;--dim:#aab5c5;--good:#79e2c3;--bad:#ffb680}
body{margin:auto;background:var(--bg);color:var(--text);font:14px/1.55 system-ui,sans-serif;max-width:1800px;padding:24px 3vw}
h1,h2,p,figure{margin:0}h1{font-size:23px;font-weight:620}h2{font-size:18px;overflow-wrap:anywhere}
header,nav,.row{display:flex;align-items:center;flex-wrap:wrap;gap:12px}header,.row{justify-content:space-between}
a{color:#a6cafa;text-decoration:none}a:hover{text-decoration:underline}
header a{margin-left:16px}p,small,figcaption,#position{color:var(--dim)}
nav{padding:16px 0;border-block:1px solid var(--border);margin:18px 0}
input,select,button{font:inherit;border:1px solid #46505e;background:#1b2029;color:var(--text);border-radius:6px;padding:7px 10px;max-width:100%}
button,select{cursor:pointer}button:hover{background:#344155}input{width:190px}#scene{flex:1;min-width:min(100%,280px)}
#numbers{display:grid;grid-template-columns:repeat(auto-fit,minmax(155px,1fr));gap:14px;margin:24px 0 16px}
#numbers div{border-left:2px solid #54667a;padding-left:14px;color:var(--dim)}
b{display:block;font-size:26px;line-height:1.3;color:var(--text);font-variant-numeric:tabular-nums}
.good{color:var(--good)}.bad{color:var(--bad)}#details{overflow-wrap:anywhere;margin:12px 0}
#images{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:16px 12px}
figure{min-width:0}figcaption{display:flex;justify-content:space-between;margin:0 0 6px;gap:6px}
img,.missing{display:block;width:100%;background:#07090c;aspect-ratio:640 / 432;object-fit:contain;border-radius:4px}
.missing{display:grid;place-items:center;color:var(--dim);text-align:center;padding:10px}
table{width:100%;border-collapse:collapse;font-variant-numeric:tabular-nums;text-align:right}
th,td{padding:7px 4px;border-bottom:1px solid var(--border)}th{color:var(--dim);font-weight:500}th:first-child,td:first-child{text-align:left}
#metrics{display:grid;grid-template-columns:1fr 1fr;align-items:start;gap:26px;margin-top:20px}
caption{text-align:left;font-weight:600;margin:8px 0}footer{color:var(--dim);margin-top:28px;border-top:1px solid var(--border);padding-top:14px}
@media(max-width:900px){#images{grid-template-columns:repeat(2,minmax(0,1fr))}#metrics{grid-template-columns:1fr}}
@media(max-width:550px){#images{grid-template-columns:1fr}table{font-size:12px}header a{margin:0 12px 0 0}}
</style>
<header><h1>Nerion　/　Three.js r187 四端对照</h1>
<div><a href="replay.csv">逐项表格</a><a href="matrix.json">像素数据</a><a href="strict.json">固定姿态记录</a><a href="browser/examples.json">原页记录</a></div></header>
<div id="numbers"></div>
<p id="note"></p>
<nav>
<input type="search" id="search" placeholder="查找场景名称" aria-label="查找场景名称">
<select id="status" aria-label="筛选"></select>
<button id="prev" aria-label="上一项">←</button>
<select id="scene" aria-label="选择场景"></select>
<button id="next" aria-label="下一项">→</button>
<span id="position"></span>
</nav>
<main>
<div class="row"><h2 id="title"></h2><div class="row"><span id="verdict"></span><select id="mode" aria-label="帧和重放模式"></select></div></div>
<p id="details"></p><div id="images"></div><div id="metrics"></div>
</main>
<footer>点开图片查看原始尺寸。原页 JPEG 仅供定位，像素比较使用同尺寸 RGB8 无损帧。
六组端间对比均要求平均绝对误差 ≤ 0.35 / 255，任一通道误差超过 8 / 255 的像素占比 ≤ 0.5%。
固定姿态对 Three.js 另按各场景的验收规则判断。诊断重放只提取一次场景提交，可能不包含后处理、完整动画、灯光、着色器或多视口。
<span id="runtime"></span></footer>
<script>
"use strict";
const data = __REPORT__;
const rows = data.results, s = data.summary, el = id => document.getElementById(id);
el("runtime").textContent=data.d3d12Runtime==="wine"?"D3D12 使用 Wine 转译，仍需原生 Windows 验证。":
    data.d3d12Runtime==="windows"?"D3D12 运行于 Windows。":"D3D12 运行环境未记录。";
const names = {three:"Three.js", metal:"Metal", gles:"GLES / ANGLE", vulkan:"Vulkan", d3d12:"D3D12"};
const filters = [
 ["所有场景", x=>true], ["固定姿态", x=>!!x.strict],
 ["固定姿态未通过", x=>x.strict && !(x.strict.passed && x.strict.consistent)],
 ["缺少固定姿态", x=>!x.strict], ["原页有问题", x=>!x.browser],
 ["重放缺少输入", x=>!x.capture.length], ["后端执行失败", x=>x.capture.length && !x.diagnostic.fourRendered],
 ["重放近纯色", x=>x.diagnostic.fourRendered && !x.diagnostic.nonempty],
 ["重放端间超差", x=>x.diagnostic.nonempty && !x.diagnostic.consistent],
 ["重放端间达标", x=>x.diagnostic.consistent], ["重放逐像素一致", x=>x.diagnostic.identical],
 ["重放端间及参考达标", x=>x.diagnostic.matches],
 ["缺少四端对照", x=>x.compared===false],
 ["重放端间一致但偏离参考", x=>x.diagnostic.consistent && !x.diagnostic.flat.length &&
      Object.values(x.diagnostic.reference).some(r=>!r.passed)],
 ...Object.entries(names).filter(([key])=>key!=="three").map(([key,name])=>
    [name+" 与参考超差", x=>x.diagnostic.nonempty && !x.diagnostic.flat.length &&
       x.diagnostic.reference[key]?.passed===false])
];
if (s.changes) {
    filters.push(["重放新增达标",x=>s.changes.improved.includes(x.id)],
                 ["重放由达标转超差",x=>s.changes.regressed.includes(x.id)]);
}
function add(root,tag,text,style) {
    const child=document.createElement(tag);
    if (text!==undefined) child.textContent=text;
    if (style) child.className=style;
    root.append(child);
    return child;
}
for (const [label, value] of [["原页通过",s.browser+" / "+s.scoped],
    ["已有四端像素对照",(s.compared??s.fourRendered)+" / "+s.scoped],
    ["固定姿态双重通过",s.strict_both+" / "+rows.filter(x=>x.strict).length],
    ["四端重放出图",s.fourRendered],["重放有颜色变化",s.nonempty],
    ["重放六组端间达标",s.consistent],["重放逐像素一致",s.identical],
    ["重放端间及参考达标",s.matches+" / "+(s.validReferences??s.nonempty)]]) {
    const box=add(el("numbers"),"div");
    add(box,"b",value);
    box.append(label);
}
el("note").textContent="固定姿态覆盖 "+rows.filter(x=>x.strict).length+" 个场景、"+s.strict_frames+
    " 帧。诊断重放单独统计，不能用于认定完整示例通过。";
if (s.changes) {
    const c=s.changes;
    el("note").append(" 同输入重放达标 "+c.previous+" → "+s.consistent+
        "，新增 "+c.improved.length+" 项，退回 "+c.regressed.length+" 项。");
}
filters.forEach(([name,test],i)=>el("status").add(new Option(name+"  ·  "+rows.filter(test).length,i)));
function table(label, values, againstThree) {
    if (!Object.keys(values).length) return;
    const node=add(el("metrics"),"table");
    add(node,"caption",label);
    const head=add(node,"tr");
    for (const name of ["后端","平均误差","> 8 像素","最大误差"]) add(head,"th",name);
    for (const [key,result] of Object.entries(values)) {
        const line=add(node,"tr");
        const title=add(line,"td",key.split("/").map(k=>names[k]).join(" ↔ "));
        if (result.differenceX8) {
            const link=add(title,"a","　差异 ×8");
            link.href="differences/"+el("scene").value+"/"+result.differenceX8;
            link.target="_blank";
            link.rel="noopener";
        }
        if (result.error) {
            add(line,"td",result.error,"bad").colSpan=3;
            continue;
        }
        const style=againstThree && el("mode").value!=="replay" ? "" : (result.passed?"good":"bad");
        for (const key of ["mean","above8"]) {
            const unit=key==="mean"?"":"%";
            const cell=add(line,"td",result[key].toFixed(4)+unit,style);
            if (result.previous && result.previous[key]!==result[key]) {
                cell.append(document.createElement("br"));
                add(cell,"small","原 "+result.previous[key].toFixed(4)+unit);
            }
        }
        add(line,"td",result.max);
    }
}
function picture(name,src,tag,original) {
    const box=add(el("images"),"figure");
    const caption=add(box,"figcaption",name);
    if (original) {
        const before=add(caption,"a","查看改前原图");
        before.href=original;
        before.target="_blank";
        before.rel="noopener";
    } else add(caption,"small",tag);
    if (!src) return add(box,"div","无可用画面","missing");
    const link=add(box,"a");
    link.href=src;
    link.target="_blank";
    link.rel="noopener";
    const image=add(link,"img");
    image.alt=name;
    image.src=src;
}
function frame() {
    const item=rows.find(x=>x.id===el("scene").value);
    if (!item) return;
    const id=item.id, pose=el("mode").value;
    const fixed=pose!=="replay", score=fixed?item.strict.frames[pose]:item.diagnostic;
    const accepted=fixed?item.strict.passed && item.strict.consistent:score.matches;
    const verdict=el("verdict");
    verdict.className=accepted?"good":"bad";
    verdict.textContent=fixed ? (accepted?"全帧双重通过":!item.strict.passed?"参考未通过":"存在端间超差帧") :
        !score.fourRendered?"画面不齐":score.flat.length?"近纯色，未计入":
        Object.keys(score.reference).length!==4?"缺少参考":accepted?"端间及参考均达标":
        score.consistent?"四端一致，偏离 Three.js":"端间误差超限";
    const notes=[];
    if (!item.browser) notes.push("原页 "+item.browserStatus,...item.issues.map(x=>x.message.slice(0,160)));
    if (!fixed) {
        if (item.capture.error) notes.push(item.capture.error);
        else notes.push(...(item.capture.reasons||[]));
        for (const [name,status] of Object.entries(item.native)) {
            if (!["rendered","no scene"].includes(status)) notes.push(names[name]+"  "+status);
        }
    }
    if (score.flat.length) notes.push("近纯色 "+score.flat.map(k=>names[k]).join("、"));
    el("details").textContent=notes.join(" · ");
    el("images").replaceChildren();
    el("metrics").replaceChildren();
    picture("原页预览",item.preview?"browser/frames/"+id+".jpg":null,"仅供定位");
    for (const [key,name] of Object.entries(names)) {
        const ref=key==="three";
        const src=fixed?"images/strict/"+id+"/frame-"+pose+"-"+key+".png":
            ref?(item.capture.length?"scene-audit/reference/"+id+".png":null):
            item.native[key]==="rendered"?"diagnostics/"+id+"/"+key+".png":null;
        const original=score.originals?.includes(key)?"baseline/"+src:null;
        picture(name,src,ref?(fixed?"固定姿态参考":"单次提交参考"):score.flat.includes(key)?"近纯色":"",original);
    }
    table("六组后端对照",score.pairs,false);
    table("相对 Three.js",score.reference,true);
    history.replaceState(null,"","#"+id);
}
let visible=[];
function selectScene() {
    const item=visible[el("scene").selectedIndex];
    el("position").textContent=(el("scene").selectedIndex+1)+" / "+visible.length;
    el("prev").disabled=el("next").disabled=visible.length<2;
    document.querySelector("main").hidden=!item;
    if (!item) return;
    el("title").textContent=item.id;
    const mode=el("mode");
    mode.replaceChildren();
    for (const [key,row] of Object.entries(item.strict?.frames||{})) {
        mode.add(new Option("固定姿态 · 帧 "+key+(row.consistent?"":" · 超差"),key));
    }
    mode.add(new Option("诊断重放","replay"));
    if (el("status").selectedIndex>=5) mode.value="replay";
    frame();
}
function filter() {
    const query=el("search").value.trim().toLowerCase();
    const current=location.hash.slice(1);
    visible=rows.filter(x=>filters[el("status").selectedIndex][1](x) && x.id.toLowerCase().includes(query));
    const list=el("scene");
    list.replaceChildren(...visible.map(x=>new Option(x.id,x.id)));
    if (visible.some(x=>x.id===current)) list.value=current;
    else if (!current && !query) list.selectedIndex=Math.max(0,visible.findIndex(x=>x.strict && !x.strict.consistent));
    selectScene();
}
function step(dir) {
    if (!visible.length) return;
    el("scene").selectedIndex=(el("scene").selectedIndex+dir+visible.length)%visible.length;
    selectScene();
}
el("prev").onclick=()=>step(-1);
el("next").onclick=()=>step(1);
el("scene").onchange=selectScene;
el("mode").onchange=frame;
el("search").oninput=el("status").onchange=filter;
filter();
</script>
</html>
"""


def Main():
    """Use relative image paths and embedded JSON so file URLs need no HTTP server."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    root = parser.parse_args().output
    data = json.loads((root / "matrix.json").read_text())
    for item in data["results"]:
        key = item["id"]
        item["preview"] = (root / "browser" / "frames" / (key + ".jpg")).is_file()
        required = []
        if item["capture"].get("length"):
            required.append(root / "scene-audit/reference" / (key + ".png"))
        for backend, status in item["native"].items():
            if status == "rendered":
                image = Path("diagnostics") / key / (backend + ".png")
                required.append(root / image)
                if data["summary"].get("changes") and (root / "baseline" / image).is_file():
                    item["diagnostic"].setdefault("originals", []).append(backend)
        for frame in item.get("strict", {}).get("frames", {}):
            for backend in (*item["native"], "three"):
                image = Path("images/strict") / key / f"frame-{frame}-{backend}.png"
                required.append(root / image)
                if data["summary"].get("changes") and (root / "baseline" / image).is_file():
                    item["strict"]["frames"][frame].setdefault("originals", []).append(backend)
        for score in (item["diagnostic"], *item.get("strict", {}).get("frames", {}).values()):
            for pair in score["pairs"].values():
                if pair.get("differenceX8"):
                    required.append(root / "differences" / key / pair["differenceX8"])
        for image in required:
            if not image.is_file():
                raise FileNotFoundError(image)
    encoded = json.dumps(data, ensure_ascii=False, separators=(",", ":")).replace("<", "\\u003c")
    page = PAGE if (root / "replay.csv").is_file() else PAGE.replace('<a href="replay.csv">逐项表格</a>', "")
    if (root / "poses.csv").is_file():
        page = page.replace('<a href="matrix.json">', '<a href="poses.csv">逐帧表格</a><a href="matrix.json">')
    (root / "index.html").write_text(page.replace("__REPORT__", encoded), encoding="utf8")


if __name__ == "__main__":
    Main()
