"use strict";

/** Maps only spans whose physical lines have identical spelling after trimming outer whitespace. */
function mapDraftRanges(draft, preprocessed, ranges) {
    if (draft === preprocessed) return ranges;
    const lines = text => {
        let offset = 0;
        return text.split("\n").map(line => {
            const entry = { start: offset, text: line };
            offset += line.length + 1;
            return entry;
        });
    };
    const from = lines(preprocessed);
    const to = lines(draft);
    const rejected = [0];
    const pairs = from.map(({ start, text }, index) => {
        const target = to[index];
        const equal = target && text.trim() === target.text.trim();
        rejected.push(rejected[index] + (equal ? 0 : 1));
        return equal ? {
            oldIndent: text.length - text.trimStart().length,
            newIndent: target.text.length - target.text.trimStart().length,
            oldStart: start,
            newStart: target.start,
            contentLength: text.trim().length
        } : null;
    });
    const lineAt = offset => {
        let lo = 0;
        let hi = from.length;
        while (lo + 1 < hi) {
            const mid = (lo + hi) >>> 1;
            if (from[mid].start <= offset) lo = mid;
            else hi = mid;
        }
        return lo;
    };
    const project = (pair, offset) => pair.newStart + pair.newIndent
        + clamp(offset - pair.oldStart - pair.oldIndent, 0, pair.contentLength);
    return ranges.map(range => {
        if (!range) return null;
        const first = lineAt(range.start);
        const last = lineAt(range.end - 1);
        if (rejected[last + 1] !== rejected[first]) return null;
        const start = project(pairs[first], range.start);
        const end = project(pairs[last], range.end);
        return end > start ? { start, end } : null;
    });
}

const stages = {
    0: { name: "Vertex" },
    4: { name: "Fragment", seed: `#version 450
layout(location = 0) in vec3 varyingColor;
layout(location = 0) out vec4 fragmentColor;

void main() {
    fragmentColor = vec4(varyingColor, 1.0);
}
` },
    5: { name: "Compute", seed: `#version 450
layout(local_size_x = 1) in;

void main() {
}
` }
};

class AstiPlayground {
    constructor(initial) {
        this.initial = initial;
        this.compileButton = asti("compile");
        this.linkButton = asti("link-stages");
        this.edited = asti("edit-view");
        this.expanded = asti("pp-view");
        this.draftPane = asti("editor");
        this.generatedPane = asti("generated");
        this.stage = asti("stage");
        this.diagnostics = asti("diagnostics");
        this.label = asti("compile-state");
        this.editors = new Map();
        this.snapshots = new Map();
        this.latestInput = null;
        this.lastCheck = null;
        this.generated = null;
        this.draftRanges = [];
        this.view = "draft";
        this.ready = false;
        this.linked = false;
        this.pending = null;
        this.sequence = 0;
        this.inspector = new AstiInspector(this);
        this.showStage();
        this.compileButton.addEventListener("click", () => this.compile());
        this.stage.addEventListener("change", () => this.showStage());
        this.linkButton.addEventListener("click", () => this.toggleLink());
        this.edited.addEventListener("click", () => this.showPane("draft"));
        this.expanded.addEventListener("click", () => this.showPane("preprocessed"));
        this.startWorker();
    }

    get activeStage() {
        return Number(this.stage.value);
    }

    editorFor(stage) {
        if (this.editors.has(stage)) return this.editors.get(stage);
        const host = document.createElement("div");
        host.className = "asti-stage-editor";
        host.hidden = true;
        this.draftPane.append(host);
        const editor = AstiEditor.mount(host, stages[stage].seed ?? this.initial, {
            compile: () => this.compile(),
            changed: () => this.changed(),
            navigate: offset => {
                if (stage !== this.activeStage || !this.isCurrent()) return;
                const id = nearestAstNode(this.draftRanges, offset, null);
                if (id >= 0) this.inspector.selectNode(id);
            }
        });
        const record = { host, editor };
        this.editors.set(stage, record);
        return record;
    }

    showStage() {
        const { host, editor } = this.editorFor(this.activeStage);
        for (const record of this.editors.values()) record.host.hidden = record.host !== host;
        this.editor = editor;
        this.editor.mark(null);
        this.showSnapshot();
        this.showPane("draft");
        this.changed();
    }

    toggleLink() {
        this.linked = !this.linked;
        this.linkButton.setAttribute("aria-pressed", String(this.linked));
        this.stage.querySelector('option[value="5"]').disabled = this.linked;
        this.compileButton.textContent = this.linked ? "Compile & link" : "Compile";
        if (this.linked && this.activeStage === 5) {
            this.stage.value = "0";
            this.showStage();
        } else {
            this.changed();
        }
    }

    startWorker() {
        try {
            const code = new TextDecoder().decode(this.decode("worker-code"));
            const blobUrl = URL.createObjectURL(new Blob([code], { type: "text/javascript" }));
            try {
                this.worker = new Worker(blobUrl);
            } finally {
                URL.revokeObjectURL(blobUrl);
            }
            this.worker.onmessage = ({ data }) => this.receive(data);
            this.worker.onerror = () => this.fail("The browser could not start the WebAssembly compiler.");
            const binary = this.decode("wasm").buffer;
            this.worker.postMessage({ binary }, [binary]);
        } catch (error) {
            this.fail(error.message || String(error));
        }
    }

    decode(id) {
        return Uint8Array.from(atob(asti(id).textContent.trim()), char => char.charCodeAt(0));
    }

    showPane(view) {
        if (view === "preprocessed" && !this.generated) return;
        this.view = view;
        const preprocessed = view === "preprocessed";
        this.draftPane.hidden = preprocessed;
        this.generatedPane.hidden = !preprocessed;
        this.edited.setAttribute("aria-pressed", String(!preprocessed));
        this.expanded.setAttribute("aria-pressed", String(preprocessed));
        if (!preprocessed) this.editor.refresh();
    }

    isCurrent() {
        return this.latestInput?.source === this.editor.getText();
    }

    changed() {
        if (!this.ready || this.pending) return;
        const last = this.lastCheck;
        if (last && last.linked === this.linked
            && (this.linked || last.shaders[0].stage === this.activeStage)
            && last.shaders.every(({ stage, source }) => this.editorFor(stage).editor.getText() === source)) {
            this.report(last.status, last.message, last.error);
        } else {
            this.report(this.linked ? "Compile & link to check both stages" : "Edited · compile to check");
        }
    }

    report(state, message = "", error = false) {
        this.label.textContent = state;
        this.label.classList.toggle("asti-error", error);
        this.diagnostics.textContent = message;
        this.diagnostics.hidden = !message;
    }

    compile() {
        if (!this.ready || this.pending) return;
        const shaders = (this.linked ? [0, 4] : [this.activeStage]).map(stage => ({
            stage, source: this.editorFor(stage).editor.getText()
        }));
        this.pending = { id: ++this.sequence, shaders, linked: this.linked };
        this.compileButton.disabled = true;
        this.report(this.linked ? "Compiling & linking…" : "Compiling & checking…");
        this.worker.postMessage(this.pending);
    }

    receive(result) {
        if (result.ready) {
            this.ready = true;
            this.compile();
            return;
        }
        if (!this.pending || result.id !== this.pending.id) {
            if (!this.ready && result.error) this.fail(result.error);
            return;
        }
        const request = this.pending;
        this.pending = null;
        this.compileButton.disabled = false;
        if (result.error) {
            this.report("Compiler error", result.error, true);
            return;
        }
        const messages = [];
        let syntaxFailed = false;
        let semanticsFailed = false;
        for (const [i, output] of result.results.entries()) {
            const input = request.shaders[i];
            if (output.ast) this.snapshots.set(input.stage, { input, ast: output.ast });
            else syntaxFailed = true;
            if (output.semanticError) semanticsFailed = true;
            if (output.diagnostics) messages.push(`${stages[input.stage].name} · compile\n${output.diagnostics}`);
            if (output.semanticError) messages.push(`${stages[input.stage].name} · semantics\n${output.semanticError}`);
        }
        if (result.linkError) messages.push(`Program · link\n${result.linkError}`);
        const status = syntaxFailed ? "Compile failed" : semanticsFailed ? "Semantic check failed"
            : result.linkError ? "Program link failed" : request.linked ? "Vertex + Fragment linked"
            : "Compiled · Program checks passed";
        this.lastCheck = {
            ...request,
            status,
            message: messages.join("\n\n"),
            error: syntaxFailed || semanticsFailed || Boolean(result.linkError)
        };
        if (result.results.some(output => output.stage === this.activeStage && output.ast)) {
            this.showSnapshot();
        }
        if (syntaxFailed) this.showPane("draft");
        this.changed();
    }

    showSnapshot() {
        const snapshot = this.snapshots.get(this.activeStage);
        this.latestInput = snapshot?.input;
        this.generated = null;
        this.draftRanges = [];
        this.generatedPane.replaceChildren();
        this.expanded.disabled = !snapshot;
        if (!snapshot) {
            this.inspector.show([]);
            this.showPane("draft");
            return;
        }
        const { source, nodes } = snapshot.ast;
        const physical = sourceRanges(source, nodes);
        this.draftRanges = mapDraftRanges(snapshot.input.source, source, physical);
        const host = document.createElement("div");
        host.className = "asti-scroll asti-source";
        host.tabIndex = 0;
        host.setAttribute("aria-label", "Preprocessed source");
        this.generatedPane.append(host);
        this.generated = new SourcePane(source, physical, id => this.inspector.selectNode(id), host);
        this.editor.mark(null);
        this.inspector.show(nodes);
    }

    highlight(id, reveal) {
        if (this.view === "preprocessed") return this.generated?.highlight(id, reveal) || "";
        const range = this.isCurrent() ? this.draftRanges[id] : null;
        if (range) return this.editor.mark(range, reveal);
        this.editor.mark(null);
        if (reveal && this.generated?.ranges[id]) {
            this.showPane("preprocessed");
            return this.generated.highlight(id, true);
        }
        return "";
    }

    fail(message) {
        this.worker?.terminate();
        this.ready = false;
        this.pending = null;
        this.compileButton.disabled = true;
        this.report("Compiler unavailable", message, true);
    }
}

const playground = new AstiPlayground(JSON.parse(asti("starter").textContent));
