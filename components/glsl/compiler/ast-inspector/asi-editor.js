import { basicSetup } from "codemirror";
import { indentWithTab } from "@codemirror/commands";
import { HighlightStyle, StreamLanguage, getIndentUnit, indentUnit, syntaxHighlighting } from "@codemirror/language";
import { shader } from "@codemirror/legacy-modes/mode/clike";
import { EditorSelection, StateEffect, StateField, countColumn } from "@codemirror/state";
import { Decoration, EditorView, keymap } from "@codemirror/view";
import { tags } from "@lezer/highlight";

const setSpan = StateEffect.define();
const span = StateField.define({
    create: () => Decoration.none,
    update(value, transaction) {
        if (transaction.docChanged) value = Decoration.none;
        for (const effect of transaction.effects) {
            if (effect.is(setSpan)) {
                const range = effect.value;
                value = range ? Decoration.set([
                    Decoration.mark({ class: "asti-editor-span" }).range(range.start, range.end)
                ]) : Decoration.none;
            }
        }
        return value;
    },
    provide: field => EditorView.decorations.from(field)
});

const colors = HighlightStyle.define([
    { tag: [tags.keyword, tags.controlKeyword, tags.operatorKeyword], color: "var(--keyword)" },
    { tag: [tags.typeName, tags.standard(tags.typeName)], color: "var(--type)" },
    { tag: [tags.number, tags.bool, tags.atom], color: "var(--literal)" },
    { tag: tags.string, color: "var(--string)" },
    { tag: tags.comment, color: "var(--comment)" },
    { tag: [tags.meta, tags.processingInstruction], color: "var(--control)" },
    { tag: [tags.standard(tags.variableName), tags.definition(tags.variableName)], color: "var(--accent)" }
]);

function insertIndent({ state, dispatch }) {
    if (state.selection.ranges.some(range => !range.empty)) return indentWithTab.run({ state, dispatch });
    const unit = getIndentUnit(state);
    const changes = state.changeByRange(range => {
        const line = state.doc.lineAt(range.head);
        const column = countColumn(line.text.slice(0, range.head - line.from), state.tabSize);
        const text = " ".repeat(unit - column % unit);
        return { changes: { from: range.head, insert: text }, range: EditorSelection.cursor(range.head + text.length) };
    });
    dispatch(state.update(changes, { userEvent: "input.indent", scrollIntoView: true }));
    return true;
}

export function mount(parent, doc, { compile, changed, navigate }) {
    const editor = new EditorView({
        parent,
        doc,
        extensions: [
            keymap.of([
                { key: "Mod-Enter", run: () => { compile(); return true; } },
                { ...indentWithTab, run: insertIndent }
            ]),
            indentUnit.of("    "),
            basicSetup,
            StreamLanguage.define(shader),
            syntaxHighlighting(colors),
            EditorView.theme({}, { dark: true }),
            EditorView.contentAttributes.of({ "aria-label": "GLSL source", spellcheck: "false" }),
            span,
            EditorView.updateListener.of(update => { if (update.docChanged) changed(); }),
            EditorView.domEventHandlers({
                click(event, view) {
                    if (!view.state.selection.main.empty) return false;
                    const position = view.posAtCoords({ x: event.clientX, y: event.clientY });
                    if (position !== null) navigate(position);
                    return false;
                }
            })
        ]
    });
    return {
        getText: () => editor.state.doc.toString(),
        refresh: () => editor.requestMeasure(),
        mark(range, reveal = false) {
            const effects = [setSpan.of(range)];
            if (range && reveal) effects.push(EditorView.scrollIntoView(range.start, { y: "center" }));
            editor.dispatch({ effects });
            if (!range) return "";
            const line = editor.state.doc.lineAt(range.start);
            return `${line.number}:${range.start - line.from + 1}`;
        }
    };
}
