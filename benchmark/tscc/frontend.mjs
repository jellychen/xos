/**
 * @file frontend.mjs
 * @brief Compare native compilation with the independent TypeScript 7 compiler.
 */
import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { readFileSync } from "node:fs";
import { API } from "typescript/unstable/sync";
import { createVirtualFileSystem } from "typescript/unstable/fs";
import { createScanner, SyntaxKind as K } from "typescript/unstable/ast";

const fixtures = [
    "",
    "const a: number = 1 + 2 * 3;",
    "export let 变量 = '🙂';\r\n// line\nconst m = 0x10 + 0b11;",
    "const re = /a[b/]+/giu; const ratio = a / b;",
    "const a = [1, 2]; const b = {x, foo: 2} as const;",
    "const s = `hello ${name} ${x + 1}!`;",
    "let x = obj.foo?.bar(1) ?? 0;",
    "function f<T>(x: T): T {return x;}",
    "const g = (x: number) => x > 0 ? x : 0;",
    "type T<A> = A extends string ? A : never;",
    "type A<T> = { [K in keyof T]?: T[K] };",
    "interface Box<T>{ a?: T; b(x: T): string }",
    "class C { #x = 1; get x(){return this.#x;} }",
    "enum State { A, B = 2 }",
    "import {x as y} from 'x'; export {y};",
    "if (ok) {run()} else throw err;",
    "try { run(); } catch(e) { throw e; } finally { close(); }",
    "const opts = {flag: true} satisfies Config;",
    "const x = 9007199254740991 + 1;",
    "const x = ;",
    "const a = <number>x; const b = a ? (x) : y;",
    "function isName(x: unknown): x is string { return typeof x === 'string'; }",
    "const f = (a: number) => { return a; }; function noop() {}",
    "class C{ constructor(){this.x=0} get x(){return 2;} set x(v){this.a=v;} }",
    "const demo = items.map(x=>x + 1);",
    "const list: number[] = [1, 2];",
    "type First<T> = T extends [infer U, ...any[]] ? U : never;",
    "type PublicAPI = { name: string; id: number; };",
    "#define CAT(a,b) a ## b\nconst CAT(item,42) = 0;",
    "#define ARROW(x) (x: number) => x\nconst f = ARROW(n);",
    "type X = readonly (string | number)[];",
    "const n = 6 / 2; const ok = !n || n > 3;",
    "function f<T extends {}>(x:T){return x;}",
    "for(let i=0;i<3;i++){} for(const x of xs) run(x);",
    "import data from './data.json' with {type:'json'};",
    "namespace Foo { export type X = string; } @foo class C { static x = 1; }",
    "type Pair = [a: number, b?: string]; const q = <T>(x:T):T => x;",
    "const z: Map<string, Array<number>> = new Map(); const q = x >>> 3; x >>= 1;",
    "const ge = x >= 1; const lt = y <= 3;",
    "type EventName<T> = `on${T}`;",
    "type T = `on${string}`;",
    "const π = 3.14; const n = 123_456n;",
    "const obj = {a: 1, ...other}; const z = obj?.a ?? 2;",
    "const add = (a:number,b:number):number => a+b;",
    "const fn = <const T,>(x:T) => x;",
    "type F = (x: number) => number; const f:F = x => x + 1;",
    "class Derived extends Base implements I { constructor(public x:number) {} run() {return this.x} }",
    "function f() { return\n42; }",
    "const tag = html`<p>${x}</p>`;",
    "async function f(a: number) { await using file = open(); return await foo(a); }",
    "const q = foo<string>(1); const k = 2 ** 3 ** 2;",
    "const z = <A/>;",
    "const {a, b: renamed} = src; const [first, ...rest] = items;",
    "#define STEP 3\n#if defined(STEP) && STEP > 1\nconst n = STEP + 4;\n#else\ninvalid !\n#endif",
    "#define TWICE(x) ((x) * 2)\nconst y = TWICE(5);",
    "#define N 1\nconst s = 'N'; const t = `N ${N}`; class C { #x = N; }",
    "const View = <T,>(x: T) => <div id={x}>Hello {x}</div>;",
];
// Pair operators across binding powers in both directions, including equal precedence.
const operators = ["+", "-", "*", "/", "%", "**", "<<", ">>", ">>>", "&", "^", "|",
    "&&", "||", "===", "!==", "<=", ">="];
for (const left of operators) {
    fixtures.push(operators.map((right, i) => `const x${i} = a ${left} b ${right} c;`).join("\n"));
}
fixtures.push(
    "const 𐐀 = 1; const 你好 = 𐐀 + 1;",
    "const a\u200cb = 0o755; const n = .125e-3;",
    "const c = a?.b?.[k] ?? obj?.x;",
    "const s = \`a\${\`b\${c}\`}d\`;",
    "const x = 1_234.567_8; const y = 0b1010_0001n;",
    "const v = a?.2:1;",
    "const a\u00a0=\u00a01;\u2028const b = 2;",
    "const s = 'escaped\\\'quote';",
    "const ok = /[a-z&&b]/v.test(s);",
    "const a = 1; /* comment\n*/ const b = 2;",
    "const t = { x: 1 } as const;",
    "do { run() } while (ok); while(x) x--; debugger;",
);
// Associativity, postfix chains and shared prefixes of distinct productions.
fixtures.push(
    "a = b = c = d; const v = a ** b ** c; const w = a - b - c;",
    "const v = a ? b ? c : d : e ? f : g; const n = (a, b, c);",
    "const v = a?.b?.[index]?.(x).y; const x = f<T>(a)[0]!.x;",
    "type Result = A.B.C<string>[][0] | (X & Y)[] | Z;",
    "type Result<T> = T extends A | B ? T extends A ? X : Y : Z;",
    "const x = a as T satisfies U; x >>>= 2; x **= y ** z;",
    "outer: for (const key in obj) { if (key) continue outer; break; }",
    "for (;;) { break; } for (const value of values) { use(value); }",
    "const {a: {b}, c = 1, ...rest} = item; const [x, , y] = list;",
    "const obj = { [key]: value, foo, ...rest, run() { return foo; } };",
    "interface I { (x: T): U; new (name: string): I; [key: string]: T; }",
    "type Factory = new (name: string) => Item; type Ref = import('pkg').Item;",
    "const box = class Box { value = 1; };",
    "import * as lib from 'lib'; export * as ns from 'lib';",
    "const v = base" + ".child".repeat(128) + ";",
    "type Ref = Root" + ".Child".repeat(128) + ";",
    "type Matrix = T" + "[]".repeat(128) + ";",
    "const sum = first" + " + value".repeat(128) + ";",
);
fixtures.push(
    "declare const version: string; const local = 1;",
    "declare function foo(x: number): void;",
    "const enum Color { Blue, Red }",
    "export default class { value = true; }",
    "const path = import.meta.url;",
    "const inst = new ns.Box<T>(x); class Derived extends ns.Box<T> {}",
    "export class A { method(x: number) { return x; } }",
    "declare module 'demo' { export const value: string; }",
    "declare module 'other' { const value: string; export = value; }",
    "const a = 1; export default a;",
    "function* numbers() { yield 1; yield 2; }",
);
const inputs = process.argv.slice(3);
const cases = inputs.length ? inputs.map(path => [path, readFileSync(path, "utf8")]) :
    fixtures.map((text, i) => [`case${i}.${text.includes("<div") || text.includes("<A/") ? "tsx" : text.startsWith("type PublicAPI") ? "d.ts" : "ts"}`, text]);
if (!inputs.length) {
    const declaration = new URL("../net-proxy/harmonyos/index.d.ts", import.meta.url);
    cases.push(["index.d.ts", readFileSync(declaration, "utf8")]);
    cases.push(["assertion.ts", "const a = <Error>({ name: 'x' }); const id = <T>(x: T) => x;"]);
    cases.push(["mapping.ts", "type R<T> = { -readonly [P in keyof T as P]-?: T[P] };"]);
    cases.push(["inference.ts", "type A<T> = T extends (p: infer P) => any ? P : never;"]);
    cases.push(["predicate.ts", "export function check(x: unknown): asserts x is number {}"]);
    cases.push(["optional.ts", "interface Options { get?: string; set?: (s: string) => void }"]);
    cases.push(["separator.ts", "0b01__11; 0x_110; 1.0e+0_;"]);
    cases.push(["escape.ts", String.raw`const invalid = "\u{_10ffff}";`]);
    cases.push(["empty-index.ts", "var results = number[];"]);
    cases.push(["generic.js", "/** @template T\n * @param {T} x\n * @returns {T} */\nfunction f(x) { return x; }"]);
    cases.push(["shifts.ts", "type F = Array<<T>(x: T) => T>; const x = 3 << 1;"]);
    cases.push(["asi.ts", "const n = 1; function f() { throw\nn; }"]);
    cases.push(["condition.ts", "const y = a ? (x) : f => f;"]);
    cases.push(["members.ts", "class C { async static {} constructor<T>() {} x: this; }"]);
    cases.push(["regexp.ts", "if (a) /abc/.test(s); const b = undefined / 2;"]);
    cases.push(["tuple.ts", "type Pair = [name: string, ...extra: number[]];"]);
    cases.push(["legacy.ts", "import x from 'data' assert { type: 'json' };"]);
    cases.push(["import-type.ts", "type T = import('pkg', { with: { 'resolution-mode': 'import' } }).T;"]);
    cases.push(["nested.js", "/** @typedef {number} A.B.C */\n/** @type {A.B.C} */\nlet count = 0;"]);
    cases.push(["tag.js", "/** @import { X } from './x' */\n/** @type {X} */\nlet value;"]);
    cases.push(["callback.js", "/** @callback Fn\n * @param {string} x\n * @returns {number} */\nfunction foo() {}"]);
    cases.push(["adjacent.tsx", "const view = <div />\n<div />;"]);
    cases.push(["text.tsx", "const view = <div>></div>;"]);
    cases.push(["recovery.ts", "const obj = { x; y; z };"]);
    cases.push(["unclosed.ts", "export { a, from './dep';"]);
    cases.push(["invalid-name.ts", "import { a as 'alias' } from './dep';"]);
    cases.push(["generic-super.ts", "class C extends Base { constructor() { super<string>(); } }"]);
    cases.push(["template-end.ts", "const value = `left\\`"]);
    cases.push(["template.js", "/** @template const T\n * @param {T} v */\nfunction id(v) {return v;}"]);
    cases.push(["wrapped.js", "/** @typedef {{\n *    x: number,\n *    y: string\n * }} Pair */\nlet v;"]);
    cases.push(["multi.js", "/** @typedef {string} Name\n * @typedef {number} Count */\nlet n;"]);
    cases.push(["overload.js", "/** @overload\n * @param {string} x\n * @returns {string} */\nfunction id(x) { return x; }"]);
    cases.push(["member.js", "class C { /** @typedef {string} Text */\n/** @type {Text} */\nname; }"]);
    cases.push(["visibility.js", "class C { constructor() { /** @private */\nthis.value = 1; } }"]);
    cases.push(["constraint.js", "/** @template {string} [T=string] */\nclass Box {}"]);
    cases.push(["instantiation.ts", "Foo<T>.bar();"]);
    cases.push(["assert-import.ts", "type T = import('pkg', { assert: { 'resolution-mode': 'import' } }).T;"]);
    cases.push(["doc-path.js", "/** @param {Object[]} items\n * @param {Object} items[].meta\n * @param {string} items[].meta.label\n * @param {number} items[].value */\nfunction read(items) { return items[0].meta.label; }"]);
    cases.push(["doc-keys.js", "/** @typedef {Object} Options\n * @property {string} [data-name]\n * @property {Object} ui\n * @property {number} ui.width */\nlet options;"]);
    cases.push(["doc-chain.js", "/** @param {number} n */\nexports.foo = exports.bar = function(n) { return n; };"]);
    cases.push(["doc-templates.js", "/** @template {number} T,U\n * @param {T} x\n * @param {U} y */\nfunction pair(x,y) { return [x,y]; }"]);
    cases.push(["doc-default.js", "/** @template {unknown[]} [T=[]] */\nclass Bag {}"]);
    cases.push(["doc-inline.js", "/** @type {number} */\nvar /** @type {string} */ a, /** @type {number} */ b;"]);
    cases.push(["doc-catch.js", "try {} catch (/** @type {any} */ err) {}"]);
    cases.push(["doc-satisfies.js", "/** @satisfies {Record<string, never>} */\nmodule.exports = {};"]);
    cases.push(["doc-escaped.js", "/** @param {number} \\u0061 */\nfunction echo(a) { return a; }"]);
    cases.push(["doc-optional.js", "/** @param {...*=} args */\nfunction log(...args) {}"]);
    cases.push(["doc-multi.js", "/** @type {number}\n * @type {string} */\nvar count;"]);
    cases.push(["doc-assignment.js", "/** @type {number} */\nlet x = 0;\n/** @typedef {number} Alias */\n(2 * x);"]);
    cases.push(["doc-empty-type.js", "/** @typedef Unused */\nlet result;"]);
    cases.push(["doc-nullable.js", "/** @param {???!?number?=} value */\nfunction g(value) {}"]);
    cases.push(["doc-return.js", "/** @typedef {number} Count */\n(1 + 2);"]);
    cases.push(["doc-this.js", "/** @this {string} */\nfunction len() { return this.length; }"]);
    cases.push(["doc-duplicate-label.js", "outer: for (;;) { outer: for (;;) { break outer; } }"]);
    cases.push(["doc-with.js", "function getX(o) { with (o) { return x; } }"]);
    cases.push(["doc-heritage.js", "/** @implements { A } */\nclass B {}"]);
    cases.push(["doc-tuple.js", "/** @param {[[string[]?]?]} [x] */\nfunction f(x) {}"]);
    cases.push(["doc-typed-return.js", "function make() { /** @type {(n:number) => number} */\n return (n) => n; }"]);
    cases.push(["broken-number.ts", "1.0e_+10;"]);
    cases.push(["missing-declaration.ts", "@dec\nawait 1"]);
    cases.push(["missing-argument.ts", "f(,a);"]);
    cases.push(["broken-signature.ts", "interface A { x()?: number; }"]);
    cases.push(["invalid-reference.ts", '/// <reference path="broken.ts />\nclass A {}']);
    cases.push(["bad-escape.ts", "const a = `\\u${1}`;"]);
    cases.push(["bad-parameter.ts", "function f(...this: A) {}"]);
    cases.push(["missing-import.ts", "import\nimport { a } from 'b';"]);
}
const files = {};
const records = new Map();
const binary = process.argv[2];
for (const [name, source] of cases) {
    const run = spawnSync(binary, [name], { input: source, encoding: "utf8", timeout: 5000,
        maxBuffer: 64 * 1024 * 1024 });
    assert.equal(run.status, 0, name + run.stderr);
    const split = run.stdout.indexOf("SOURCE\n");
    assert.ok(split >= 0);
    const path = "/tscc/" + records.size + "-" + name.split("/").at(-1);
    files[path] = run.stdout.slice(split + 7);
    const lines = run.stdout.slice(0, split).trimEnd().split("\n");
    const rows = tag => lines.filter(line => line.startsWith(tag + " ")).map(line =>
        line.split(" ").slice(1));
    records.set(path, { tokens: rows("T"), nodes: rows("A"), errors: rows("D"), opt: rows("O") });
    if (source.includes("#define STEP")) {
        const folded = rows("O").find(row => row[8] === "7");
        assert.ok(folded);
        assert.equal(source.slice(+folded[6], +folded[7]), "STEP + 4");
        assert.doesNotMatch(files[path], /invalid/);
    }
    if (source.includes("#define CAT")) {
        assert.match(files[path], /item42/);
    }
    if (source.includes("#define TWICE")) {
        assert.match(files[path], /\(\s*5\s*\)\s*\*\s*2/);
    }
    if (source.includes("#define N ")) {
        assert.match(files[path], /'N'/);
        assert.match(files[path], /#x\s*=\s*1/);
    }
    if (source === fixtures[1]) {
        assert.ok(rows("O").some(row => row[8] === "7"));
        assert.ok(rows("A").some(row => +row[0] === K.BinaryExpression));
    }
}
const config = "/tscc/tsconfig.json";
files[config] = JSON.stringify({files: Object.keys(files), compilerOptions: {
    target: "esnext", module: "nodenext", jsx: "preserve", allowJs: true, noLib: true, types: [],
}});
const api = new API({fs: createVirtualFileSystem(files)});
let failures = 0;
let total = 0;
function Compare(path, label, actual, expected) {
    for (let i = 0; i < Math.max(actual.length, expected.length); i++) {
        if (!actual[i] || !expected[i] || expected[i].some((v, j) => +actual[i][j] !== v)) {
            console.error(path, label, i, "native", actual[i]?.slice(0, 6), "tsc", expected[i]);
            failures++;
            return;
        }
        total++;
    }
}
try {
    const snapshot = api.updateSnapshot({openProjects: [config]});
    const program = snapshot.getProject(config).program;
    for (const [path, native] of records) {
        const file = program.getSourceFile(path);
        const scanner = createScanner(false, file.languageVariant, file.text);
        const tokens = [];
        for (;;) {
            let kind = scanner.scan();
            if (kind === K.PrivateIdentifier && scanner.getTokenStart() === scanner.getTokenEnd()) {
                kind = scanner.reScanHashToken();
            }
            tokens.push([kind, scanner.getTokenStart(), scanner.getTokenEnd()]);
            if (kind === K.EndOfFile) break;
            assert.ok(scanner.getTokenEnd() > scanner.getTokenStart());
        }
        const nodes = [];
        function Visit(node) {
            const children = [];
            node.forEachChild(child => { children.push(child); });
            nodes.push([node.kind, node.pos, node.getStart(), node.end, node.flags, children.length]);
            children.forEach(Visit);
        }
        Visit(file);
        Compare(path, "token", native.tokens, tokens);
        Compare(path, "node", native.nodes, nodes);
        Compare(path, "diagnostic", native.errors,
            program.getSyntacticDiagnostics(path).map(d => [d.code, d.pos, d.end]));
    }
    snapshot.dispose();
} finally {
    api.close();
}
assert.equal(failures, 0);
console.log(`tscc vs TypeScript 7.0.2 passed ${cases.length} files and ${total} records`);
