"use strict";

const asti = id => document.getElementById("asti-" + id);
const pretty = value => value.replaceAll("_", " ").toLowerCase();
const label = node => [node.syntax ? pretty(node.syntax) : node.op || pretty(node.kind), node.name]
    .filter(Boolean).join("  ·  ");

// Store a display entry per edge, but materialize each shared semantic subtree only once.
function makeEntries(nodes) {
    if (!nodes.length) return { entries: [], canonical: [] };
    const entries = [{ id: 0, parent: -1, depth: 0, role: "", shared: false, children: [] }];
    const canonical = [0];
    for (let i = 0; i < entries.length; ++i) {
        const entry = entries[i];
        if (entry.shared || entry.id === null) continue;
        for (const [id, role] of nodes[entry.id].children) {
            const index = entries.length;
            const shared = id !== null && canonical[id] !== undefined;
            entry.children.push(index);
            entries.push({ id, role, shared, parent: i, depth: entry.depth + 1, children: [] });
            if (id !== null && !shared) canonical[id] = index;
        }
    }
    return { entries, canonical };
}

// Convert physical UTF-8 boundaries to DOM offsets once, including non-BMP characters.
function sourceRanges(source, nodes) {
    const map = new Uint32Array(new TextEncoder().encode(source).length + 1);
    let bytes = 0;
    let chars = 0;
    for (const character of source) {
        const code = character.codePointAt(0);
        const width = code < 128 ? 1 : code < 2048 ? 2 : code < 65536 ? 3 : 4;
        for (let i = 0; i < width; ++i) map[bytes++] = chars;
        chars += character.length;
    }
    map[bytes] = chars;
    return nodes.map(node => {
        const limit = node.offset + node.length;
        if (!node.length || limit > bytes || node.offset >= bytes) return null;
        const start = map[node.offset];
        const end = map[limit];
        return end > start ? { start, end } : null;
    });
}

// Display-only tokens use DOM offsets, independently of the AST's byte spans.
const glslKeywords = new Set((
    "attribute break buffer case centroid coherent const continue default discard do else flat for " +
    "highp if in inout invariant layout lowp mediump noperspective out patch precise precision " +
    "readonly restrict return sample shared smooth struct subroutine switch uniform varying volatile " +
    "while writeonly"
).split(" "));
const glslTypes = /^(?:void|bool|int|uint|float|double|atomic_uint|sampler|[biud]?vec[234]|d?mat[234](?:x[234])?|[iu]?(?:sampler|image|texture)[A-Z1-9][A-Za-z0-9]*|[iu]?subpassInput(?:MS)?|u?int(?:8|16|32|64)_t|float(?:16|32|64)_t|(?:[iuf](?:8|16|32|64)|bfloat16)vec[234]|f(?:16|32|64)mat[234](?:x[234])?|accelerationStructureEXT|rayQueryEXT)$/;

function tokenizeSource(source) {
    const lexemes = /\/\/[^\r\n]*|\/\*[\s\S]*?(?:\*\/|$)|"(?:\\[^\r\n]|[^"\\\r\n])*"?|#[\t ]*[a-zA-Z_]\w*|(?:0[xX][\da-fA-F]+[uUlL]*|(?:\d+\.\d*|\.\d+|\d+)(?:[eE][+-]?\d+)?(?:[fFhH]|[lL][fF]|[uU][lLsS]?|[lLsS][uU]?)?)|[a-zA-Z_]\w*/g;
    const tokens = [];
    for (const match of source.matchAll(lexemes)) {
        const word = match[0];
        const start = match.index;
        const end = start + word.length;
        let kind;
        if (word.startsWith("/")) kind = "comment";
        else if (word.startsWith('"')) kind = "string";
        else if (word.startsWith("#")) kind = "directive";
        else if (/^[\d.]/.test(word) || word === "true" || word === "false") kind = "number";
        else if (glslKeywords.has(word)) kind = "keyword";
        else if (glslTypes.test(word)) kind = "type";
        else if (word.startsWith("gl_")) kind = "builtin";
        else {
            let cursor = end;
            while (/[\t \r\n]/.test(source[cursor] ?? "")) ++cursor;
            if (source[cursor] === "(") kind = "call";
        }
        if (kind) tokens.push({ start, end, kind });
    }
    return tokens;
}

class SourcePane {
    constructor(source, ranges, navigate, element = asti("source")) {
        this.element = element;
        this.source = source;
        this.ranges = ranges;
        this.lines = [];
        this.highlighted = [];
        this.navigate = navigate;
        if (!source) {
            const empty = document.createElement("p");
            empty.className = "asti-empty";
            empty.textContent = "No source was included in this report.";
            this.element.append(empty);
            return;
        }
        const fragment = document.createDocumentFragment();
        const scan = { tokens: tokenizeSource(source), next: 0 };
        let start = 0;
        for (const newline of source.matchAll(/\r\n|\r|\n/g)) {
            this.addLine(fragment, start, newline.index, scan);
            start = newline.index + newline[0].length;
        }
        this.addLine(fragment, start, source.length, scan);
        this.element.append(fragment);
        this.element.addEventListener("click", event => this.onClick(event));
    }

    addLine(fragment, start, end, scan) {
        const row = document.createElement("div");
        row.className = "asti-line";
        row.dataset.line = this.lines.length;
        const gutter = document.createElement("span");
        gutter.className = "asti-number";
        gutter.setAttribute("aria-hidden", "true");
        gutter.textContent = this.lines.length + 1;
        const code = document.createElement("code");
        const tokens = [];
        while (scan.tokens[scan.next]?.end <= start) ++scan.next;
        for (let i = scan.next; i < scan.tokens.length && scan.tokens[i].start < end; ++i) {
            tokens.push(scan.tokens[i]);
        }
        const line = { row, code, start, end, tokens };
        this.paintLine(line);
        row.append(gutter, code);
        this.lines.push(line);
        fragment.append(row);
    }

    // Split at selection boundaries while keeping each piece's original syntax color.
    paintLine(line, selection) {
        const fragment = document.createDocumentFragment();
        const write = (parent, start, end) => {
            if (start >= end) return;
            let cursor = start;
            for (const token of line.tokens) {
                if (token.end <= start) continue;
                if (token.start >= end) break;
                const a = Math.max(start, token.start);
                const b = Math.min(end, token.end);
                if (cursor < a) parent.append(this.source.slice(cursor, a));
                const span = document.createElement("span");
                span.className = "asti-tok-" + token.kind;
                span.textContent = this.source.slice(a, b);
                parent.append(span);
                cursor = b;
            }
            if (cursor < end) parent.append(this.source.slice(cursor, end));
        };
        let mark = null;
        if (selection) {
            const start = Math.max(line.start, Math.min(line.end, selection.start));
            const end = Math.max(start, Math.min(line.end, selection.end));
            write(fragment, line.start, start);
            mark = document.createElement("mark");
            write(mark, start, end);
            fragment.append(mark);
            write(fragment, end, line.end);
        } else {
            write(fragment, line.start, line.end);
        }
        line.code.replaceChildren(fragment);
        return mark;
    }

    lineAt(offset) {
        let lo = 0;
        let hi = this.lines.length;
        while (lo + 1 < hi) {
            const mid = (lo + hi) >>> 1;
            if (this.lines[mid].start <= offset) lo = mid;
            else hi = mid;
        }
        return lo;
    }

    highlight(id, reveal) {
        const range = this.ranges[id];
        for (const line of this.highlighted) {
            line.row.classList.remove("asti-selected");
            this.paintLine(line);
        }
        this.highlighted = [];
        if (!range || !this.lines.length) return "";
        const first = this.lineAt(range.start);
        const last = this.lineAt(range.end - 1);
        let firstMark = null;
        for (let i = first; i <= last; ++i) {
            const line = this.lines[i];
            const mark = this.paintLine(line, range);
            if (i === first) firstMark = mark;
            line.row.classList.add("asti-selected");
            this.highlighted.push(line);
        }
        if (reveal) firstMark.scrollIntoView({ block: "nearest", inline: "nearest" });
        return `${first + 1}:${range.start - this.lines[first].start + 1}`;
    }

    onClick(event) {
        const row = event.target.closest(".asti-line");
        if (!row || !window.getSelection()?.isCollapsed) return;
        const line = this.lines[Number(row.dataset.line)];
        let offset = null;
        if (line.code.contains(event.target)) {
            const position = document.caretPositionFromPoint?.(event.clientX, event.clientY);
            const caret = position ? null : document.caretRangeFromPoint?.(event.clientX, event.clientY);
            const target = position?.offsetNode ?? caret?.startContainer;
            if (target && line.code.contains(target)) {
                const range = document.createRange();
                range.selectNodeContents(line.code);
                range.setEnd(target, position?.offset ?? caret.startOffset);
                offset = line.start + range.toString().length;
            }
        }
        const best = nearestAstNode(this.ranges, offset, line);
        if (best >= 0) this.navigate(best);
    }
}

// Prefer the smallest span containing the caret, or intersecting the clicked line number.
function nearestAstNode(ranges, offset, line) {
    let best = -1;
    let rank = Infinity;
    for (let id = 0; id < ranges.length; ++id) {
        const range = ranges[id];
        if (!range) continue;
        const hit = offset === null
            ? range.start <= line.end && range.end > line.start
            : range.start <= offset && offset < range.end;
        const size = range.end - range.start;
        if (hit && size <= rank) {
            best = id;
            rank = size;
        }
    }
    return best;
}

const card = { width: 192, height: 50, stepX: 248, stepY: 73 };
const minZoom = 0.08;
const maxZoom = 2.5;
const clamp = (value, low, high) => Math.max(low, Math.min(high, value));

/** Assigns a row to each visible leaf and centers every parent over its children. */
function layoutTree(entries, closed) {
    const rows = [];
    const positions = new Map();
    const columns = [];
    const stack = entries.length ? [0] : [];
    while (stack.length) {
        const index = stack.pop();
        rows.push(index);
        const entry = entries[index];
        (columns[entry.depth] ??= []).push(index);
        if (!closed.has(index)) {
            for (let i = entry.children.length - 1; i >= 0; --i) stack.push(entry.children[i]);
        }
    }
    let nextY = 0;
    // The reverse preorder puts the rightmost leaves first. Invert the results to restore order.
    for (let i = rows.length - 1; i >= 0; --i) {
        const index = rows[i];
        const { depth, children } = entries[index];
        let y;
        if (children.length && !closed.has(index)) {
            y = (positions.get(children[0]).y + positions.get(children.at(-1)).y) / 2;
        } else {
            y = nextY;
            nextY += card.stepY;
        }
        positions.set(index, { x: depth * card.stepX, y });
    }
    const lastY = Math.max(0, nextY - card.stepY);
    for (const point of positions.values()) point.y = lastY - point.y;
    const edgeColumns = columns.map(column => column.flatMap(index => {
        const children = entries[index].children;
        if (!children.length || closed.has(index)) return [];
        return [{ index, children, top: positions.get(children[0]).y,
            bottom: positions.get(children.at(-1)).y + card.height }];
    }));
    const width = Math.max(0, columns.length - 1) * card.stepX + card.width;
    return { rows, positions, columns, edgeColumns, width, height: lastY + card.height };
}

class AstiCamera {
    constructor() {
        this.x = 0;
        this.y = 0;
        this.scale = 1;
        this.animation = null;
        this.motion = matchMedia("(prefers-reduced-motion: reduce)");
    }

    project(point) {
        return { x: point.x * this.scale + this.x, y: point.y * this.scale + this.y };
    }

    unproject(point) {
        return { x: (point.x - this.x) / this.scale, y: (point.y - this.y) / this.scale };
    }

    stop() {
        this.animation = null;
    }

    pan(dx, dy) {
        this.stop();
        this.x += dx;
        this.y += dy;
    }

    zoom(scale, anchor, destination = anchor) {
        const point = this.unproject(anchor);
        this.stop();
        this.scale = clamp(scale, minZoom, maxZoom);
        this.x = destination.x - point.x * this.scale;
        this.y = destination.y - point.y * this.scale;
    }

    moveTo(x, y, scale, animate) {
        this.stop();
        if (animate && !this.motion.matches) {
            this.animation = { start: performance.now(), from: [this.x, this.y, this.scale], to: [x, y, scale] };
        } else {
            Object.assign(this, { x, y, scale });
        }
    }

    update(now) {
        if (!this.animation) return false;
        const { start, from, to } = this.animation;
        const progress = clamp((now - start) / 280, 0, 1);
        const ease = 1 - (1 - progress) ** 4;
        [this.x, this.y, this.scale] = from.map((value, i) => value + (to[i] - value) * ease);
        if (progress === 1) this.stop();
        return this.animation !== null;
    }
}

class TreePane {
    constructor(nodes, entries, onSelect) {
        this.onSelect = onSelect;
        this.viewport = asti("viewport");
        this.canvas = asti("tree");
        this.context = this.canvas.getContext("2d");
        this.camera = new AstiCamera();
        this.zoomLabel = asti("zoom");
        this.zoomIn = asti("zoom-in");
        this.zoomOut = asti("zoom-out");
        this.frame = 0;
        this.pointers = new Map();
        this.gesture = null;
        this.revealed = new Set();
        const theme = getComputedStyle(document.documentElement);
        this.colors = Object.fromEntries(
            ["ink", "muted", "rule", "accent", "selection", "hover", "edge", "panel",
                "dot", "badge", "type", "control", "literal"].map(
                name => [name, theme.getPropertyValue("--" + name).trim()]));
        this.setGraph(nodes, entries);
        new ResizeObserver(() => {
            if (this.selected < 0) this.fit(false);
            else this.revealNode(this.selected, false);
            this.schedule();
        }).observe(this.viewport);
        this.bindInput();
    }

    setGraph(nodes, entries) {
        this.nodes = nodes;
        this.entries = entries;
        this.closed = new Set(entries.flatMap((entry, i) => entry.depth >= 1 && entry.children.length ? [i] : []));
        this.selected = -1;
        this.path = new Set();
        this.hover = -1;
        this.camera.moveTo(0, 0, 1, false);
        this.rebuild();
        this.fit(false);
        const expandable = entries.some(entry => entry.children.length);
        asti("collapse").disabled = asti("expand").disabled = !expandable;
        this.zoomLabel.textContent = "100%";
        for (const id of ["zoom-out", "zoom-in", "fit"]) asti(id).disabled = !entries.length;
    }

    bindInput() {
        this.canvas.addEventListener("pointerdown", event => this.startPointer(event));
        this.canvas.addEventListener("pointermove", event => this.movePointer(event));
        this.canvas.addEventListener("pointerup", event => this.endPointer(event, true));
        this.canvas.addEventListener("pointercancel", event => this.endPointer(event, false));
        this.canvas.addEventListener("lostpointercapture", event => this.endPointer(event, false));
        this.canvas.addEventListener("pointerleave", () => {
            this.hover = -1;
            delete this.canvas.dataset.hit;
            this.schedule();
        });
        this.canvas.addEventListener("wheel", event => {
            event.preventDefault();
            const unit = event.deltaMode === 1 ? 16 : event.deltaMode === 2 ? this.height : 1;
            const delta = clamp((event.deltaY || event.deltaX) * unit, -180, 180);
            this.camera.zoom(this.camera.scale * Math.exp(-delta * 0.0024), this.eventPoint(event));
            this.schedule();
        }, { passive: false });
        this.canvas.addEventListener("keydown", event => this.onKey(event));
        this.zoomOut.addEventListener("click", () => this.stepZoom(1 / 1.22));
        this.zoomIn.addEventListener("click", () => this.stepZoom(1.22));
        asti("fit").addEventListener("click", () => this.fit());
    }

    get width() { return this.viewport.clientWidth; }
    get height() { return this.viewport.clientHeight; }

    eventPoint(event) {
        const rect = this.canvas.getBoundingClientRect();
        return { x: event.clientX - rect.left, y: event.clientY - rect.top };
    }

    pinchInfo() {
        const [a, b] = this.pointers.values();
        return { x: (a.x + b.x) / 2, y: (a.y + b.y) / 2, span: Math.hypot(b.x - a.x, b.y - a.y) };
    }

    startPointer(event) {
        if (event.button !== 0 || this.pointers.size >= 2) return;
        this.canvas.focus({ preventScroll: true });
        this.canvas.setPointerCapture(event.pointerId);
        this.camera.stop();
        const point = this.eventPoint(event);
        this.pointers.set(event.pointerId, point);
        if (this.pointers.size === 1) this.gesture = { origin: point, moved: false };
        else this.gesture.moved = true;
    }

    movePointer(event) {
        const point = this.eventPoint(event);
        const previous = this.pointers.get(event.pointerId);
        if (!previous) {
            if (this.pointers.size) return;
            const hit = this.hit(point);
            this.hover = hit?.index ?? -1;
            this.canvas.toggleAttribute("data-hit", Boolean(hit));
        } else if (this.pointers.size === 2) {
            const before = this.pinchInfo();
            this.pointers.set(event.pointerId, point);
            const after = this.pinchInfo();
            this.camera.zoom(this.camera.scale * after.span / Math.max(1, before.span), before, after);
        } else {
            const { origin, moved } = this.gesture;
            if (!moved && Math.hypot(point.x - origin.x, point.y - origin.y) >= 5) {
                this.gesture.moved = true;
            }
            if (this.gesture.moved) {
                const from = moved ? previous : origin;
                this.camera.pan(point.x - from.x, point.y - from.y);
            }
            this.pointers.set(event.pointerId, point);
        }
        if (this.gesture?.moved) this.canvas.setAttribute("data-dragging", "");
        this.schedule();
    }

    endPointer(event, activate) {
        if (!this.pointers.delete(event.pointerId) || this.pointers.size) return;
        this.canvas.removeAttribute("data-dragging");
        if (activate && !this.gesture.moved) {
            const hit = this.hit(this.eventPoint(event));
            if (hit?.toggle) this.toggle(hit.index);
            else if (hit) this.select(hit.index, true);
        }
        this.gesture = null;
        this.schedule();
    }

    rebuild(anchor = -1, animate = false) {
        const before = this.layout?.positions.get(anchor);
        const oldPositions = this.layout?.positions;
        this.layout = layoutTree(this.entries, this.closed);
        this.rows = this.layout.rows;
        this.positions = this.layout.positions;
        const after = this.positions.get(anchor);
        if (before && after) this.camera.pan(0, (before.y - after.y) * this.camera.scale);
        this.revealed = new Set(animate && !this.camera.motion.matches && oldPositions
            ? this.rows.filter(index => !oldPositions.has(index)) : []);
        this.revealStart = performance.now();
        asti("visible").textContent = this.rows.length ? `${this.rows.length} visible` : "";
        this.schedule();
    }

    stepZoom(factor) {
        this.camera.zoom(this.camera.scale * factor, { x: this.width / 2, y: this.height / 2 });
        this.schedule();
    }

    fit(animate = true) {
        if (!this.rows.length || !this.width || !this.height) return;
        const { width, height } = this.layout;
        const scale = clamp(Math.min((this.width - 48) / width, (this.height - 88) / height, 1.12),
            minZoom, maxZoom);
        this.camera.moveTo((this.width - width * scale) / 2,
            (this.height - height * scale - 32) / 2, scale, animate);
        this.schedule();
    }

    schedule() {
        if (!this.frame) this.frame = requestAnimationFrame(now => {
            this.frame = 0;
            this.draw(now);
        });
    }

    hit(screenPoint) {
        const { x, y } = this.camera.unproject(screenPoint);
        const depth = Math.floor(x / card.stepX);
        const column = this.layout.columns[depth];
        if (!column || x - depth * card.stepX > card.width) return null;
        const row = this.lowerBound(column, y - card.height);
        const index = column[row];
        const point = this.positions.get(index);
        if (!point || y < point.y) return null;
        return { index, toggle: x >= point.x + card.width - 31 && this.entries[index].children.length > 0 };
    }

    lowerBound(column, y) {
        let lo = 0;
        let hi = column.length;
        while (lo < hi) {
            const mid = (lo + hi) >>> 1;
            if (this.positions.get(column[mid]).y < y) lo = mid + 1;
            else hi = mid;
        }
        return lo;
    }

    drawBackdrop(ctx) {
        const spacing = 22 * this.camera.scale * Math.max(1, Math.ceil(16 / (22 * this.camera.scale)));
        const modulo = value => ((value % spacing) + spacing) % spacing;
        ctx.fillStyle = this.colors.dot;
        ctx.beginPath();
        for (let y = modulo(this.camera.y); y < this.height; y += spacing) {
            for (let x = modulo(this.camera.x); x < this.width; x += spacing) {
                ctx.rect(x, y, 1, 1);
            }
        }
        ctx.fill();
    }

    draw(now) {
        const { width, height, context: ctx } = this;
        if (!ctx || !width || !height) return;
        const moving = this.camera.update(now);
        const ratio = window.devicePixelRatio || 1;
        if (this.canvas.width !== Math.round(width * ratio)) this.canvas.width = Math.round(width * ratio);
        if (this.canvas.height !== Math.round(height * ratio)) this.canvas.height = Math.round(height * ratio);
        ctx.setTransform(ratio, 0, 0, ratio, 0, 0);
        ctx.clearRect(0, 0, width, height);
        this.drawBackdrop(ctx);
        if (!this.rows.length) {
            ctx.fillStyle = this.colors.muted;
            ctx.font = "14px system-ui";
            ctx.fillText("This report has no AST root.", 22, 38);
            return;
        }
        const { x, y, scale } = this.camera;
        this.zoomLabel.textContent = Math.round(scale * 100) + "%";
        this.zoomOut.disabled = scale <= minZoom;
        this.zoomIn.disabled = scale >= maxZoom;
        const first = this.camera.unproject({ x: 0, y: 0 });
        const last = this.camera.unproject({ x: width, y: height });
        ctx.translate(x, y);
        ctx.scale(scale, scale);
        this.drawEdges(ctx, first, last);
        const fade = clamp((now - this.revealStart) / 170, 0, 1);
        const minDepth = Math.max(0, Math.floor((first.x - card.width) / card.stepX));
        const maxDepth = Math.min(this.layout.columns.length - 1, Math.floor(last.x / card.stepX));
        for (let depth = minDepth; depth <= maxDepth; ++depth) {
            const column = this.layout.columns[depth];
            for (let i = this.lowerBound(column, first.y - card.height); i < column.length; ++i) {
                const index = column[i];
                if (this.positions.get(index).y > last.y) break;
                ctx.globalAlpha = this.revealed.has(index) ? 0.24 + 0.76 * fade : 1;
                this.drawNode(ctx, index);
            }
        }
        ctx.globalAlpha = 1;
        if (fade === 1) this.revealed.clear();
        if (moving || this.revealed.size) this.schedule();
    }

    drawEdges(ctx, first, last) {
        const highlighted = [];
        ctx.beginPath();
        const firstDepth = Math.max(0, Math.ceil(first.x / card.stepX) - 1);
        const lastDepth = Math.min(this.layout.edgeColumns.length - 1,
            Math.floor((last.x - card.width) / card.stepX));
        for (let depth = firstDepth; depth <= lastDepth; ++depth) {
            const groups = this.layout.edgeColumns[depth];
            // At each depth the sibling groups occupy disjoint vertical intervals.
            let lo = 0;
            let hi = groups.length;
            while (lo < hi) {
                const mid = (lo + hi) >>> 1;
                if (groups[mid].bottom < first.y) lo = mid + 1;
                else hi = mid;
            }
            for (let i = lo; i < groups.length && groups[i].top <= last.y; ++i) {
                const { index, children } = groups[i];
                const start = this.positions.get(index);
                for (const child of children) {
                    const end = this.positions.get(child);
                    if (Math.max(start.y, end.y) + card.height / 2 < first.y
                        || Math.min(start.y, end.y) + card.height / 2 > last.y) continue;
                    if (this.path.has(child)) highlighted.push([start, end]);
                    else this.traceEdge(ctx, start, end);
                }
            }
        }
        ctx.strokeStyle = this.colors.edge;
        ctx.lineWidth = 1.2;
        ctx.stroke();
        if (highlighted.length) {
            ctx.beginPath();
            for (const [start, end] of highlighted) this.traceEdge(ctx, start, end);
            ctx.strokeStyle = this.colors.accent;
            ctx.lineWidth = 2;
            ctx.stroke();
        }
    }

    traceEdge(ctx, from, to) {
        const x = from.x + card.width;
        const y = from.y + card.height / 2;
        const endY = to.y + card.height / 2;
        const bend = (x + to.x) / 2;
        ctx.moveTo(x, y);
        ctx.bezierCurveTo(bend, y, bend, endY, to.x, endY);
    }

    drawNode(ctx, index) {
        const entry = this.entries[index];
        const node = this.nodes[entry.id];
        const { x, y } = this.positions.get(index);
        const c = this.colors;
        const selected = index === this.selected;
        ctx.beginPath();
        ctx.roundRect(x, y, card.width, card.height, 8);
        ctx.fillStyle = selected ? c.selection : index === this.hover ? c.hover : c.panel;
        ctx.fill();
        ctx.strokeStyle = selected ? c.accent : this.path.has(index) ? c.edge : c.rule;
        ctx.lineWidth = selected ? 1.7 : 1;
        ctx.stroke();

        const branch = entry.children.length > 0;
        const tint = node?.op ? c.type : node?.kind === "CONSTANT_UNION" ? c.literal
            : node && ["SELECTION", "SWITCH", "LOOP", "BRANCH"].includes(node.kind) ? c.control : c.accent;
        ctx.fillStyle = tint;
        ctx.beginPath();
        ctx.arc(x + 13, y + 16, 2.6, 0, Math.PI * 2);
        ctx.fill();
        if (this.camera.scale >= 0.28) {
            ctx.save();
            ctx.beginPath();
            ctx.rect(x + 22, y + 2, card.width - (branch ? 53 : 30), card.height - 4);
            ctx.clip();
            ctx.fillStyle = c.ink;
            ctx.font = "600 12px system-ui";
            ctx.fillText(node ? node.name || (node.syntax ? pretty(node.syntax) : node.op || pretty(node.kind))
                : "Empty slot", x + 22, y + 20);
            ctx.fillStyle = tint;
            ctx.font = "10.5px ui-monospace, Menlo, monospace";
            let detail = "sequence";
            if (entry.shared) detail = "shared reference";
            else if (entry.role && entry.role !== "SEQUENCE") detail = pretty(entry.role);
            else if (node?.syntax) detail = node.name ? pretty(node.syntax) : branch
                ? `${entry.children.length} children` : "syntax";
            else if (node) detail = node.type ? node.type.replace(/^Ebt/, "").toLowerCase() : pretty(node.kind);
            ctx.fillText(detail, x + 22, y + 36);
            ctx.restore();
        }
        if (branch) this.drawBranchButton(ctx, index, x + card.width - 16, y + card.height / 2);
    }

    drawBranchButton(ctx, index, x, y) {
        ctx.fillStyle = this.colors.badge;
        ctx.beginPath();
        ctx.roundRect(x - 9, y - 9, 18, 18, 4);
        ctx.fill();
        ctx.strokeStyle = this.colors.accent;
        ctx.lineWidth = 1.25;
        ctx.beginPath();
        ctx.moveTo(x - 3.5, y);
        ctx.lineTo(x + 3.5, y);
        if (this.closed.has(index)) {
            ctx.moveTo(x, y - 3.5);
            ctx.lineTo(x, y + 3.5);
        }
        ctx.stroke();
    }

    toggle(index) {
        const opening = this.closed.delete(index);
        if (!opening) this.closed.add(index);
        this.rebuild(index, opening);
        if (this.selected !== -1 && !this.positions.has(this.selected)) this.select(index, false);
    }

    setAll(expanded) {
        this.closed.clear();
        if (!expanded) {
            for (let i = 0; i < this.entries.length; ++i) {
                if (this.entries[i].children.length) this.closed.add(i);
            }
        }
        this.rebuild(this.positions.has(this.selected) ? this.selected : 0, expanded);
        if (!expanded && this.rows.length) this.select(0, false);
    }

    select(index, jumpToSource) {
        if (index < 0 || index >= this.entries.length) return;
        this.path = new Set();
        for (let cursor = index; cursor >= 0; cursor = this.entries[cursor].parent) this.path.add(cursor);
        if (!this.positions.has(index)) {
            for (const parent of this.path) if (parent !== index) this.closed.delete(parent);
            this.rebuild(-1, true);
        }
        this.selected = index;
        this.revealNode(index, true);
        this.onSelect(this.entries[index], jumpToSource);
        this.schedule();
    }

    revealNode(index, animate) {
        const point = this.camera.project(this.positions.get(index));
        const w = card.width * this.camera.scale;
        const h = card.height * this.camera.scale;
        if (point.x < 14 || point.x + w > this.width - 14 || point.y < 14 || point.y + h > this.height - 42) {
            this.camera.moveTo(this.camera.x + (this.width - w) / 2 - point.x,
                this.camera.y + (this.height - h) * 0.44 - point.y, this.camera.scale, animate);
        }
    }

    onKey(event) {
        if (!this.rows.length) return;
        const row = Math.max(0, this.rows.indexOf(this.selected));
        const index = this.rows[row];
        const entry = this.entries[index];
        switch (event.key) {
        case "ArrowDown": this.select(this.rows[Math.min(row + 1, this.rows.length - 1)], false); break;
        case "ArrowUp": this.select(this.rows[Math.max(0, row - 1)], false); break;
        case "ArrowRight":
            if (entry.children.length && this.closed.has(index)) this.toggle(index);
            else if (entry.children.length) this.select(entry.children[0], false);
            break;
        case "ArrowLeft":
            if (entry.children.length && !this.closed.has(index)) this.toggle(index);
            else if (entry.parent >= 0) this.select(entry.parent, false);
            break;
        case "Enter": this.select(index, true); break;
        case "Home": this.select(this.rows[0], false); break;
        case "End": this.select(this.rows.at(-1), false); break;
        case "=":
        case "+": this.stepZoom(1.22); break;
        case "-": this.stepZoom(1 / 1.22); break;
        case "0": this.fit(); break;
        default: return;
        }
        event.preventDefault();
    }
}

// The graph controller is shared by the standalone report and the WASM playground.
class AstiInspector {
    constructor(source) {
        this.source = source;
        this.nodes = [];
        this.canonical = [];
        this.reference = asti("reference");
        this.status = asti("selection");
        this.tree = new TreePane([], [], (entry, jump) => this.select(entry, jump));
        asti("collapse").addEventListener("click", () => this.tree.setAll(false));
        asti("expand").addEventListener("click", () => this.tree.setAll(true));
    }

    show(nodes) {
        this.nodes = nodes;
        const { entries, canonical } = makeEntries(nodes);
        this.canonical = canonical;
        this.reference.hidden = true;
        this.reference.onclick = null;
        this.tree.setGraph(nodes, entries);
        asti("count").textContent = `${nodes.length.toLocaleString()} ${nodes.length === 1 ? "node" : "nodes"}`;
        this.status.textContent = entries.length ? "Select a node or click a line of source." : "No AST nodes to inspect.";
    }

    selectNode(id) {
        this.tree.select(this.canonical[id], false);
    }

    select(entry, jump) {
        const node = this.nodes[entry.id];
        const physical = this.source.highlight(entry.id, jump);
        this.reference.hidden = !entry.shared;
        this.reference.onclick = entry.shared ? () => this.selectNode(entry.id) : null;
        this.status.textContent = node
            ? [label(node), node.type, physical ? "Source " + physical : "No source span",
                node.file && node.line > 0 ? `${node.file}:${node.line}:${node.column}` : ""].filter(Boolean).join("  ·  ")
            : "Empty sequence slot";
    }
}

const reportElement = asti("data");
if (reportElement) {
    const data = JSON.parse(reportElement.textContent);
    const source = new SourcePane(data.source, sourceRanges(data.source, data.nodes),
        id => inspector.selectNode(id));
    const inspector = new AstiInspector(source);
    inspector.show(data.nodes);
    asti("filename").textContent = data.source ? data.name || "Preprocessed GLSL" : "";
}
