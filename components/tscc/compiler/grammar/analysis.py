"""Static checks for the recursive-descent grammar."""


def alternatives(tokens):
    """Split unquoted alternatives, preserving empty branches and quoted bars."""
    branches = [[]]
    for token in tokens:
        if token == "|":
            branches.append([])
        else:
            branches[-1].append(token)
    return branches


def check_left_recursion(rules, empty_symbols=()):
    """Reject calls that can return to their caller without consuming a terminal."""
    productions = {f"<{name}>": alternatives(rhs) for name, rhs in rules.items()}
    nullable = set(empty_symbols)

    # An empty alternative, or a sequence of nullable symbols, may consume nothing.
    while True:
        previous = len(nullable)
        for name, branches in productions.items():
            if any(all(term in nullable for term in branch) for branch in branches):
                nullable.add(name)
        if len(nullable) == previous:
            break

    edges = {name: [] for name in productions}
    for name, branches in productions.items():
        for branch in branches:
            for term in branch:
                if term in productions:
                    edges[name].append(term)
                if term not in nullable:
                    break

    path = []
    done = set()

    def visit(name):
        if name in done:
            return
        if name in path:
            cycle = path[path.index(name):] + [name]
            raise ValueError("Left recursion: " + " -> ".join(cycle))
        path.append(name)
        for target in edges[name]:
            visit(target)
        path.pop()
        done.add(name)

    for name in edges:
        visit(name)


def production_doc(name, tokens):
    """Render an exact BNF contract, spelling out each empty alternative."""
    prefix = f"<{name}> ::= "
    lines = [" * @code"]
    for branch in alternatives(tokens):
        line = prefix
        for token in branch or ["ε"]:
            if len(line) + len(token) > 94:
                lines.append(" * " + line.rstrip())
                line = "      "
            line += token + " "
        lines.append(" * " + line.rstrip())
        prefix = "    | "
    lines.append(" * @endcode")
    return "\n".join(lines)
