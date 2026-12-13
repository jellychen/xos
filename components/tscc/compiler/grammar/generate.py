"""Generate typed C++ syntax classes, accessors and predictive productions from TSCC BNF."""

from pathlib import Path
import os
import re
import subprocess
import sys
import textwrap

sys.dont_write_bytecode = True
from analysis import check_left_recursion, production_doc

base = Path(__file__).resolve().parent
root = base.parent
check = "--check" in sys.argv
rules = {}
notes = {}
node_ids = {}
operator_groups = {}
predictive = []
symbols = {}
for line in (base / "terminals.tsv").read_text().splitlines():
    name, _, spelling = line.partition("\t")
    symbols[name] = spelling

for line in (base / "typescript.bnf").read_text().splitlines():
    if not line or line.startswith("#"):
        continue
    grammar, _, detail = line.partition(" #")
    lhs, rhs = grammar.split("::=", 1)
    name = lhs.strip()[1:-1]
    if name in rules:
        raise ValueError(f"Duplicate rule {name}")
    rules[name] = re.findall(r'"[^"]*"|<\w+>|\|', rhs)
    if "".join(rules[name]) != rhs.replace(" ", ""):
        raise ValueError(line)
    if "@rank" in detail:
        operator_groups[name] = int(detail.split()[-1])
    elif detail:
        detail, number = detail.rsplit(" @kind ", 1)
        node_ids[name] = int(number)
        if "@parse" in detail:
            predictive.append(name)
        brief, _, fields = detail.replace("@parse", "").partition("@fields")
        notes[name] = (brief.strip(), fields.split())

external = {"Recovery", "Synthetic", "Documentation", "AutomaticSemicolon"}
for name, production in rules.items():
    for term in production:
        if term.startswith("<") and term[1:-1] not in rules.keys() | symbols.keys() | external:
            raise ValueError(f"Undefined nonterminal {term} in {name}")


check_left_recursion(rules, {"<AutomaticSemicolon>", "<Recovery>"})


def words(name):
    """Separate camel-case words according to project naming rules."""
    return re.sub("([a-z0-9])([A-Z])", r"\1_\2", name)


def enum(name):
    """Return the public syntax discriminant."""
    return words(name).upper()


def doc(text, indent=""):
    """Render a wrapped multi-line Doxygen contract."""
    lines = textwrap.wrap("@brief " + text, 94 - len(indent))
    return "\n".join(indent + s for s in ["/**", *[" * " + line for line in lines], " */"])


def write(path, brief, body):
    """Avoid unnecessary recompilation and support a read-only consistency check."""
    path = root / path
    guard = "TSCC_" + re.sub("[^A-Za-z0-9]", "_", str(path.relative_to(root))).upper()
    head = f"/**\n * @file {path.name}\n * @brief {brief}\n */\n\n"
    if path.suffix == ".h":
        body = f"#ifndef {guard}\n#define {guard}\n\n{body}\n\n#endif"
    data = head + body.strip() + "\n"
    if path.parent.name != "nodes":
        formatter = os.environ.get("CLANG_FORMAT", "clang-format")
        data = subprocess.run([formatter, "--assume-filename=" + str(path)], input=data,
                              text=True, capture_output=True, check=True).stdout
    if not path.exists() or data != path.read_text():
        if check:
            raise ValueError(f"Stale generated file {path}")
        path.parent.mkdir(exist_ok=True)
        path.write_text(data)


ordered = [*symbols, *sorted(notes, key=node_ids.get)]
for index, name in enumerate(ordered):
    if name in node_ids and node_ids[name] != index:
        raise ValueError(f"Missing or duplicate SyntaxKind before {name}")
names = {enum(n): n for n in ordered}
kinds = list(names)
if len(kinds) != len(ordered):
    raise ValueError("SyntaxKind name collision")

descriptions = {}
includes = []
aliases = []
for kind in kinds:
    name = names[kind]
    if name in symbols:
        spelling = symbols[name]
        description = f"Preserves the spelling {spelling!r} as a distinct {name} token." if spelling else {
            "Unknown": "Retains input that did not match a lexical rule.",
            "Identifier": "Names a binding or refers to a value, type or property.",
            "PrivateIdentifier": "Names a private member scoped to its declaring class.",
            "EndOfFile": "Terminates the syntax tree and owns trailing file trivia.",
            "NumericLiteral": "Preserves a numeric spelling for number evaluation and folding.",
            "BigIntLiteral": "Represents an arbitrary precision integer with the bigint suffix.",
            "RegularExpressionLiteral": "Stores the pattern and flags used to construct a RegExp.",
            "StringLiteral": "Stores a quoted string including its original escapes.",
            "TemplateHead": "Starts a template and opens its first substitution.",
            "TemplateMiddle": "Ends one substitution and introduces the next.",
            "TemplateTail": "Ends the last substitution and closes the template.",
            "NoSubstitutionTemplateLiteral": "Represents a template with no interpolated values.",
            "JsxText": "Preserves literal element content between JSX tags or expressions.",
        }.get(name, f"Retains the {name} source range for accurate source reconstruction.")
        descriptions[kind] = description
        aliases.append(doc(description) + f"\nusing {name} = SyntaxNode<Kind::{kind}>;")
        continue
    brief, fields = notes[name]
    descriptions[kind] = brief
    file = "ir-" + words(name).lower().replace("_", "-") + ".h"
    includes.append(f'#include "nodes/{file}"')
    methods = []
    for index, field in enumerate(fields):
        # Assignment modifiers precede the left operand. A type may precede the operator.
        if name == "BinaryExpression":
            index = ["OperandIndex()", "Children().size() - 2", "Children().size() - 1"][index]
        methods.append(f"""    /**
     * @brief Inspect the {words(field).replace('_', ' ').lower()} child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* {field}() const noexcept {{
        return Child({index});
    }}""")
    if name == "BinaryExpression":
        methods.append("""private:

    /**
     * @brief Skip synthetic JSDoc modifiers attached to a JavaScript assignment.
     * @return Index of the first operand or the child count during recovery.
     */
    [[nodiscard]] size_t OperandIndex() const noexcept {
        size_t index = 0;
        for (const auto* child : Children()) {
            if (child->kind_ != Kind::PRIVATE_KEYWORD && child->kind_ != Kind::PUBLIC_KEYWORD &&
                child->kind_ != Kind::PROTECTED_KEYWORD && child->kind_ != Kind::READONLY_KEYWORD &&
                child->kind_ != Kind::OVERRIDE_KEYWORD) {
                break;
            }
            ++index;
        }
        return index;
    }""")
    content = "\n\n".join([f"    using SyntaxNode<Kind::{kind}>::SyntaxNode;", *methods])
    write("ast/nodes/" + file, f"Generated {name} production from typescript.bnf.", f'''#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {{

{doc(brief)}
class {name} final : public SyntaxNode<Kind::{kind}> {{
public:

{content}
}};

}}''')

rows = [doc(descriptions[k], "    ") + f"\n    {k} = {i}," for i, k in enumerate(kinds)]
rows.append(doc("Exclusive upper bound for the syntax kind table.", "    ") +
            f"\n    COUNT = {len(kinds)},")
write("ast/ir-kind.h", "Public TypeScript 7.0.2 syntax discriminants.",
      '''#include <cstdint>

namespace XOS::TSCC {

/**
 * @brief Token, trivia and node kinds shared by the scanner, parser and optimizer.
 */
enum class Kind : std::uint16_t {
''' + "\n\n".join(rows) + '''
};

}''')

write("ast/ir-tokens.h", "Concrete token types from the lexical terminal table.",
      '#include "ir-syntax-node.h"\n\nnamespace XOS::TSCC::IR {\n\n' +
      "\n\n".join(aliases) + "\n\n}")
write("ast/ir-syntax.h", "All concrete TSCC syntax types.",
      '#include "ir-tokens.h"\n' + "\n".join(sorted(includes)))
entries = "\n".join(f"    case Kind::{k}:\n        return Construct<IR::{names[k]}>(storage, pool);" for k in kinds)
write("ast/ir-factory.cc", "Construct the C++ syntax class selected by each TypeScript kind.", '''#include "ir-factory.h"
#include "../compiler-strings.h"
#include "ir-syntax.h"

#include <memory>
#include <stdexcept>

namespace XOS::TSCC::Detail {

namespace {

/**
 * @brief Construct a concrete node in a uniform arena slot.
 * @tparam T Syntax type selected by the grammar.
 * @param storage Aligned, unused node storage.
 * @param pool Child list allocator.
 * @return Newly constructed syntax node.
 */
template <class T>
Node* Construct(void* storage, std::pmr::memory_resource* pool) {
    static_assert(sizeof(T) == sizeof(Node) && alignof(T) == alignof(Node));
    return std::construct_at(static_cast<T*>(storage), pool);
}

}

/**
 * @brief Dispatch the grammar kind to its concrete C++ class.
 * @param kind Immutable syntax kind.
 * @param storage Unoccupied node slot.
 * @param pool Allocation domain for child links.
 * @return Constructed node in the supplied slot.
 * @throws std::out_of_range If the discriminant is invalid.
 */
Node* ConstructNode(Kind kind, void* storage, std::pmr::memory_resource* pool) {
    switch (kind) {
''' + entries + '''
    default:
        throw std::out_of_range(Strings::kInvalidKind);
    }
}

}''')

def recognizer_path(name, suffix=".cc"):
    """Map a source production to its unique recognizer file."""
    return "parser/sp-" + words(name).lower().replace("_", "-") + suffix


def sync_contract(name, production):
    """Maintain just the BNF block of a hand-written recognizer."""
    file = root / recognizer_path(name)
    if not file.exists():
        raise ValueError(f"Missing recognizer for <{name}>: {file}")
    source = file.read_text()
    signature = "Parser::" + name + "("
    if source.count(signature) != 1:
        raise ValueError(f"Expected one {signature} definition in {file}")
    start = source.rindex("/**", 0, source.index(signature))
    end = source.index(" */", start)
    contract = source[start:end]
    contract = re.sub(r"^ \* @code\n.*?^ \* @endcode\n", "", contract, flags=re.M | re.S)
    marker = re.search(r"^ \* @(param|return|pre|details)", contract, flags=re.M)
    pos = marker.start() if marker else len(contract)
    data = (source[:start] + contract[:pos] + production_doc(name, production) +
            "\n" + contract[pos:] + source[end:])
    if data != source:
        if check:
            raise ValueError(f"Stale BNF contract in {file}")
        file.write_text(data)


# These entries describe AST-only categories without a source token production.
metadata = (["<Synthetic>"], ["<Documentation>"], ["<Recovery>"])
for name, production in rules.items():
    if name not in predictive and name not in operator_groups and production not in metadata:
        sync_contract(name, production)


# Only unambiguous keyword prefixes use generated dispatch. Contextual forms call
# the recursive-descent recognizers for their operands and statement bodies.
operators = {v: k for k, v in symbols.items() if v}
bodies = []
declarations = []
dispatch_cases = {}
for name in predictive:
    production = rules[name]
    if production[0][0] != '"' or "|" in production:
        raise ValueError(name)
    first = enum(operators[production[0][1:-1]])
    if first in dispatch_cases:
        raise ValueError(f"Ambiguous predictive prefix {first}")
    dispatch_cases[first] = name
    contract = f"""/**
 * @brief Recognize the {name} production after checking its leading token.
{production_doc(name, production)}
 * @param parser Shared cursor, node arena and diagnostic sink.
 * @return Detached syntax subtree owned by the program.
 */"""
    declarations.append(textwrap.indent(contract + f"\nstatic Node* {name}(Parser& parser);", "    "))
    actions = [contract, f"Node* Recognizer::{name}(Parser& parser) {{",
               "    /*", "     * Preserve the leading terminal's position before consuming it.",
               "     */", f"    auto* node = parser.Begin(Kind::{enum(name)});",
               "    ++parser.index_;", ""]
    for term in production[1:]:
        if term.startswith('"'):
            actions.append(f"    parser.Expect(Kind::{enum(operators[term[1:-1]])});")
        elif term == "<Else>":
            actions.append("    parser.Else(node);")
        elif term == "<OptionalSemi>":
            actions.append("    parser.OptionalSemi();")
        elif term == "<Semi>":
            actions.append("    parser.Semi();")
        elif term == "<Expression>" and name == "ThrowStatement":
            actions.extend(["    if (parser.Peek().newline_) {",
                            "        auto* missing  = parser.Begin(Kind::IDENTIFIER);",
                            "        missing->start_ = missing->end_ = missing->pos_;",
                            "        missing->last_ = missing->limit_ = missing->first_;",
                            "        parser.Add(node, missing);",
                            "    } else {",
                            "        parser.Add(node, parser.Expression());",
                            "    }"])
        elif term == "<Statement>" and name == "WithStatement":
            actions.extend(["    const auto outer = parser.flags_;",
                            "    parser.flags_ |= Flags::kInWithStatement;",
                            "    parser.Add(node, parser.Statement());",
                            "    parser.flags_ = outer;"])
        elif term in ("<Expression>", "<Statement>", "<Type>"):
            actions.append(f"    parser.Add(node, parser.{term[1:-1]}());")
        else:
            raise ValueError(term)
    bodies.append("\n".join([*actions, "    return parser.Finish(node);", "}"]))

# Keep terminal predicates in separate headers so precedence dispatch can inline them.
for name in operator_groups:
    members = [enum(operators[item[1:-1]]) for item in rules[name] if item != "|"]
    condition = " || ".join(f"kind == Kind::{member}" for member in members)
    write(recognizer_path(name, ".h"), f"Match the {name} operator group.",
          f'''#include "../ast/ir-kind.h"

namespace XOS::TSCC::Detail {{

/**
 * @brief Match the {name} group at binding power {operator_groups[name]}.
{production_doc(name, rules[name])}
 * @param kind Reassembled operator token.
 * @return True for a member of this group.
 */
[[nodiscard]] constexpr bool {name}(Kind kind) noexcept {{
    return {condition};
}}

}}''')

write("parser/sp-recognizer.h", "Generated statement recognizers with disjoint prefixes.",
      '''#include "../ast/ir-node.h"

namespace XOS::TSCC {

class Parser;

/**
 * @brief Stateless grammar recognizers using the calling parser's cursor and node arena.
 */
class Recognizer {
public:

''' + "\n\n".join(declarations) + '''
};

}''')
for name, implementation in zip(predictive, bodies):
    file = recognizer_path(name)
    write(file, f"Predictive {name} recognizer generated from typescript.bnf.",
          '#include "sp-recognizer.h"\n#include "sp-parser.h"\n\n'
          'namespace XOS::TSCC {\n\n' + implementation + '\n\n}')

precedence = "\n".join(
    f"    if (Detail::{name}(operatorKind)) {{ return {rank}; }}"
    for name, rank in operator_groups.items() if name != "AssignmentOperator")
cases = "\n".join(f"    case K::{k}:\n        return Recognizer::{v}(*this);" for k,v in dispatch_cases.items())
operator_headers = "\n".join(
    f'#include "{Path(recognizer_path(name, ".h")).name}"'
    for name in operator_groups if name != "AssignmentOperator")
write("parser/sp-predictive.cc", "Predictive statement dispatch and BNF binding powers.",
      '''#include "sp-parser.h"
#include "sp-recognizer.h"
''' + operator_headers + '''

namespace XOS::TSCC {

/**
 * @brief Select the production by its unambiguous leading terminal.
 * @return Parsed statement or null if contextual lookahead is needed.
 */
Node* Parser::PredictiveStatement() {
    switch (Peek().kind_) {
''' + cases + '''
    default:
        return nullptr;
    }
}

/**
 * @brief Read the precedence declared by the grammar in the active expression context.
 * @param operatorKind Reassembled operator kind.
 * @return Operator binding power or zero for a grammar boundary.
 */
int Parser::Precedence(K operatorKind) const {
    if (operatorKind == K::IN_KEYWORD && (flags_ & Flags::kDisallowIn)) {
        return 0;
    }

''' + precedence + '''
    return 0;
}

}''')

# Fixed spellings are emitted once. The generated lookup uses no dynamic initialization.
table = []
for name, spelling in symbols.items():
    if spelling:
        escaped = spelling.replace("??=", '?" "?=')
        table.append(f'    "{escaped}",')
    else:
        table.append("    {},")
write("lexical/lex-spelling.h", "Canonical terminal spelling indexed by TypeScript SyntaxKind.",
      '''#include "../ast/ir-kind.h"

#include <string_view>

namespace XOS::TSCC::Detail {

/**
 * @brief Fixed spellings from terminals.tsv. Variable-width tokens use an empty entry.
 */
inline constexpr std::string_view kSpellings[] = {
''' + "\n".join(table) + '''
};

/**
 * @brief Classify an identifier without allocating a string or probing a hash table.
 * @param text Complete identifier spelling.
 * @return Keyword category or Identifier for an ordinary name.
 */
[[nodiscard]] Kind Keyword(std::string_view text) noexcept;

/**
 * @brief Match punctuation by leading byte and longest valid spelling.
 * @param text Nonempty source suffix beginning at a punctuation candidate.
 * @param jsx Enable JSX closing delimiters.
 * @return Fixed token kind or Unknown when the prefix is not punctuation.
 */
[[nodiscard]] Kind Punctuation(std::string_view text, bool jsx) noexcept;

}''')

def dispatch(keyword):
    """Choose fixed tokens by leading byte, longest punctuation first."""
    groups = {}
    for spelling, name in operators.items():
        if spelling.isalpha() == keyword:
            groups.setdefault(spelling[0], []).append((spelling, enum(name)))
    lines = []
    for initial, group in sorted(groups.items()):
        lines.append(f"    case '{initial}':")
        for spelling, kind in sorted(group, key=lambda pair: -len(pair[0])):
            if spelling.startswith(">") and len(spelling) > 1:
                continue
            if not keyword and len(spelling) == 1:
                lines.append(f"        return Kind::{kind};")
                break
            entry = f"kSpellings[static_cast<size_t>(Kind::{kind})]"
            check = f"text == {entry}" if keyword else f"text.starts_with({entry})"
            if spelling == "</":
                check = "jsx && (text.size() < 3 || text[2] != '*') &&\n            " + check
            if spelling == "?.":
                check = "(text.size() < 3 || text[2] < '0' || text[2] > '9') &&\n            " + check
            lines.extend([f"        if ({check}) {{", f"            return Kind::{kind};", "        }"])
        else:
            lines.append("        break;")
    return "\n".join(lines)

write("lexical/lex-spelling.cc", "Allocation-free keyword and punctuation dispatch.",
      '''#include "lex-spelling.h"

namespace XOS::TSCC::Detail {

/**
 * @brief Match a complete identifier against the grammar's reserved spellings.
 * @param text Identifier after Unicode escape decoding.
 * @return Keyword category or Identifier.
 */
Kind Keyword(std::string_view text) noexcept {
    if (text.empty() || text.size() > 11) {
        return Kind::IDENTIFIER;
    }

    switch (text.front()) {
''' + dispatch(True) + '''
    default:
        break;
    }
    return Kind::IDENTIFIER;
}

/**
 * @brief Prefer longer punctuators except for right angles, which the parser combines.
 * @param text Nonempty suffix starting at the candidate token.
 * @param jsx Enable JSX closing tags.
 * @return Punctuation category or Unknown.
 */
Kind Punctuation(std::string_view text, bool jsx) noexcept {
    switch (text.front()) {
''' + dispatch(False) + '''
    default:
        return Kind::UNKNOWN;
    }
}

}''')
