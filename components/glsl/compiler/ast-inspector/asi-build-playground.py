#!/usr/bin/env python3
"""Build the repository's compiler and CodeMirror into a standalone, offline HTML file."""

import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


def run(args, env=None):
    subprocess.run(args, cwd=ROOT, check=True, env=env)


def editor_bundle(work, offline):
    npm_root = work / "editor"
    npm_root.mkdir(parents=True, exist_ok=True)
    package = (HERE / "asi-editor-package.json").read_bytes()
    lock = (HERE / "asi-editor-lock.json").read_bytes()
    fingerprint = hashlib.sha256(package + lock).hexdigest()
    stamp = npm_root / ".asi-dependencies"
    modules = npm_root / "node_modules"
    esbuild = modules / "esbuild/bin/esbuild"
    if not esbuild.is_file() or not stamp.is_file() or stamp.read_text() != fingerprint:
        (npm_root / "package.json").write_bytes(package)
        (npm_root / "package-lock.json").write_bytes(lock)
        args = ["npm", "ci", "--prefix", str(npm_root), "--ignore-scripts", "--no-fund",
                "--no-audit", "--registry=https://registry.npmjs.org",
                "--cache", str(ROOT / ".cache/npm")]
        if offline:
            args.append("--offline")
        run(args)
        stamp.write_text(fingerprint)
    output = work / "asi-editor-bundle.js"
    env = os.environ | {"NODE_PATH": str(modules)}
    run(["node", str(esbuild), str(HERE / "asi-editor.js"), "--bundle", "--minify",
         "--format=iife", "--global-name=AstiEditor", "--legal-comments=inline",
         "--outfile=" + str(output)], env)
    licenses = []
    for package_path in sorted(json.loads(lock)["packages"]):
        if not package_path or "esbuild" in package_path:
            continue
        for name in ("LICENSE", "LICENSE.md", "LICENSE.txt"):
            path = npm_root / package_path / name
            if path.is_file():
                licenses.append(package_path.removeprefix("node_modules/") + "\n" + path.read_text())
                break
    return output.read_text(), "\n\n".join(licenses)


def wasm_compiler(work, emsdk):
    env = os.environ.copy()
    env.setdefault("XMAKE_GLOBALDIR", str(ROOT / ".cache/xmake-global"))
    env["XMAKE_CONFIGDIR"] = str(work / "config")
    build = work / "wasm"
    args = ["xmake", "f", "-p", "wasm", "-a", "wasm32", "-m", "release", "-o", str(build)]
    if emsdk:
        args.append("--emsdk=" + emsdk)
    run(args, env)
    run(["xmake", "build", "glsl-asti-wasm"], env)
    location = build / "wasm/wasm32/release"
    return (location / "asi-compiler.js").read_bytes(), (location / "asi-compiler.wasm").read_bytes()


def text_block(identifier, type_, payload):
    if "</script" in payload.lower():
        raise ValueError(f"Unsafe script block: {identifier}")
    return f'<script type="{type_}" id="asti-{identifier}">{payload}</script>'


def encoded_block(identifier, payload):
    return text_block(identifier, "application/octet-stream",
                      base64.b64encode(payload).decode("ascii"))


def assemble(seed, bundle, licenses, glue, wasm):
    source = (HERE / "asi-shell.html").read_text()
    start = source.index("<!-- ASTI_SOURCE_START -->")
    end = source.index("<!-- ASTI_SOURCE_END -->", start) + len("<!-- ASTI_SOURCE_END -->")
    source = source[:start] + """
        <div class="asti-live-source">
            <div class="asti-live-stack">
                <div id="asti-editor"></div>
                <div id="asti-generated" hidden></div>
            </div>
            <pre id="asti-diagnostics" class="asti-diagnostics" role="status" hidden></pre>
        </div>""" + source[end:]
    source = source.replace("<body>", '<body class="asti-playground">', 1)
    source = source.replace("GLSL AST Inspector", "GLSL AST Playground")
    source = source.replace("<!-- ASTI_PLAYGROUND_HEADER -->", """
        <div class="asti-play-header">
            <select class="asti-stage" id="asti-stage" aria-label="Shader stage">
                <option value="0">Vertex</option>
                <option value="4">Fragment</option>
                <option value="5">Compute</option>
            </select>
            <button id="asti-link-stages" type="button" aria-pressed="false" title="Link vertex and fragment shaders together">Link stages</button>
            <button id="asti-compile" type="button" title="Compile (Ctrl/⌘ + Enter)" disabled>Compile</button>
        </div>""", 1)
    source = source.replace('<span id="asti-filename" class="asti-filename"></span>', """
        <div class="asti-play-tabs" role="group" aria-label="Source view">
            <button type="button" id="asti-edit-view" aria-pressed="true">GLSL</button>
            <button type="button" id="asti-pp-view" aria-pressed="false" disabled>Preprocessed</button>
        </div>""", 1)
    selection = '<span id="asti-selection"'
    state = '<span id="asti-compile-state" role="status">Starting compiler…</span>'
    source = source.replace(selection, state + "\n    " + selection, 1)
    source = source.replace('<script type="application/json" id="asti-data">@ASTI_DATA@</script>', "", 1)
    runtime = "\n".join((
        text_block("starter", "application/json", json.dumps(seed).replace("<", "\\u003c")),
        encoded_block("wasm", wasm),
        encoded_block("worker-code", glue + b"\n;\n" + (HERE / "asi-worker.js").read_bytes()),
        text_block("editor-license", "text/plain", licenses),
    ))
    source = source.replace("<!-- ASTI_PLAYGROUND_RUNTIME -->", runtime, 1)
    styles = (HERE / "asi-view.css").read_text() + "\n" + (HERE / "asi-playground.css").read_text()
    scripts = "\n;\n".join((bundle, (HERE / "asi-view.js").read_text(),
                            (HERE / "asi-playground.js").read_text()))
    scripts = re.sub(r"</script", lambda _: r"<\/script", scripts, flags=re.I)
    return source.replace("@ASTI_STYLE@", styles, 1).replace("@ASTI_SCRIPT@", scripts, 1)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=ROOT / "build/asi-playground/index.html")
    parser.add_argument("--work", type=Path, default=ROOT / "build/asi-playground")
    parser.add_argument("--seed", type=Path, default=HERE / "asi-demo.vert")
    parser.add_argument("--emsdk", default=os.environ.get("EMSDK"))
    parser.add_argument("--offline", action="store_true", help="Use cached npm packages only.")
    args = parser.parse_args()
    work = args.work.resolve()
    output = args.output.resolve()
    seed = args.seed.read_text(encoding="utf-8")
    glue, wasm = wasm_compiler(work, args.emsdk)
    bundle, licenses = editor_bundle(work, args.offline)
    result = assemble(seed, bundle, licenses, glue, wasm)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(result, encoding="utf-8")
    print(output)


if __name__ == "__main__":
    main()
