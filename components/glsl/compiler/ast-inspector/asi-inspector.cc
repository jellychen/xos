/**
 * @file asi-inspector.cc
 * @brief Streams the AST graph and embedded viewer into one HTML file.
 */

#include "asi-inspector.h"
#include "asi-data.h"
#include "ir-nodes.h"
#include <fstream>
#include <locale>
#include <ostream>
#include <string>
#include <unordered_map>
#include <vector>

namespace GLSL {
namespace {

#include "asi-generated.h"

/**
 * @brief Encodes UTF-8 text as JSON and prevents embedded text from closing the HTML script tag.
 * @param out Report stream.
 * @param text UTF-8 text or an empty view.
 */
void AstiString(std::ostream& out, std::string_view text) {
    constexpr char hex[] = "0123456789abcdef";
    out.put('"');
    for (unsigned char ch : text) {
        if (ch == '"' || ch == '\\') {
            out.put('\\').put(static_cast<char>(ch));
        } else if (ch < 32 || ch == '<' || ch == '>' || ch == '&') {
            out << "\\u00" << hex[ch >> 4] << hex[ch & 15];
        } else {
            out.put(static_cast<char>(ch));
        }
    }
    out.put('"');
}

/**
 * @brief Writes descriptive metadata without substituting for the graph's semantic identity.
 * @param out Report stream currently inside one node record.
 * @param node Canonical semantic node.
 */
void AstiDescribe(std::ostream& out, const IrNode& node) {
    const char*      operation = "";
    const char*      syntax    = "";
    std::string_view name;
    const IrTyped*   typed = nullptr;
    if (const auto* aggregate = node.As<IrAggregate>()) {
        typed     = aggregate;
        operation = AstiOperatorName(aggregate->op_);
        syntax = aggregate->syntax_ == IrSyntaxKind::NONE ? "" : AstiSyntaxName(aggregate->syntax_);
        name   = aggregate->name_;
    } else if (const auto* binary = node.As<IrBinary>()) {
        typed     = binary;
        operation = AstiOperatorName(binary->op_);
    } else if (const auto* unary = node.As<IrUnary>()) {
        typed     = unary;
        operation = AstiOperatorName(unary->op_);
    } else if (const auto* branch = node.As<IrBranch>()) {
        operation = AstiOperatorName(branch->flow_op_);
    } else if (const auto* symbol = node.As<IrSymbol>()) {
        typed = symbol;
        name  = symbol->name_;
    } else if (const auto* method = node.As<IrMethod>()) {
        typed = method;
        name  = method->method_;
    } else if (const auto* constant = node.As<IrConstantUnion>()) {
        typed = constant;
    } else if (const auto* selection = node.As<IrSelection>()) {
        typed = selection;
    }
    out << "\"kind\":";
    AstiString(out, AstiNodeName(node.GetKind()));
    out << ",\"op\":";
    AstiString(out, operation);
    out << ",\"syntax\":";
    AstiString(out, syntax);
    out << ",\"name\":";
    AstiString(out, name);
    out << ",\"type\":";
    AstiString(out, typed ? AstiTypeName(typed->type_.basic_type_) : "");
}

}  // namespace

void WriteAstInspectorData(
    std::ostream&    out,
    const IrNode*    root,
    std::string_view source,
    std::string_view name) {
    out << "{\"source\":";
    AstiString(out, source);
    out << ",\"name\":";
    AstiString(out, name);
    out << ",\"nodes\":[";
    std::vector<const IrNode*>                     queue;
    std::unordered_map<const IrNode*, std::size_t> ids;
    if (root != nullptr && root->GetTarget() != nullptr) {
        queue.push_back(root->GetTarget());
        ids.emplace(queue.front(), 0);
    }
    for (std::size_t index = 0; index < queue.size(); ++index) {
        const auto& node = *queue[index];
        if (index != 0) {
            out.put(',');
        }
        out.put('{');
        AstiDescribe(out, node);
        out << ",\"offset\":" << node.span_.offset_ << ",\"length\":" << node.span_.length_;
        out << ",\"line\":" << node.location_.line_ << ",\"column\":" << node.location_.column_;
        out << ",\"file\":";
        AstiString(
            out,
            node.location_.name_ ? std::string_view(*node.location_.name_) : std::string_view{});
        out << ",\"children\":[";
        bool first = true;
        for (auto* entry = node.GetChild(); entry != nullptr; entry = entry->GetSibling()) {
            if (!first) {
                out.put(',');
            }
            first = false;
            out.put('[');
            if (const auto* target = entry->GetTarget()) {
                const auto result = ids.emplace(target, queue.size());
                if (result.second) {
                    queue.push_back(target);
                }
                out << result.first->second;
            } else {
                out << "null";
            }
            out.put(',');
            AstiString(out, AstiRoleName(entry->GetRole()));
            out.put(']');
        }
        out << "]}";
    }
    out << "]}";
}

namespace {

/**
 * @brief Copies the shell and inserts only trusted assets and escaped graph data.
 * @param out Destination stream.
 * @param root Borrowed root.
 * @param source Physical source backing AST spans.
 * @param name Display name for the source.
 */
void AstiWritePage(
    std::ostream&    out,
    const IrNode*    root,
    std::string_view source,
    std::string_view name) {
    std::string_view shell     = AstiShell;
    const auto       insert_at = [&](std::string_view marker) {
        const auto position = shell.find(marker);
        out << shell.substr(0, position);
        shell.remove_prefix(position + marker.size());
    };
    insert_at("@ASTI_STYLE@");
    out << AstiStyle;
    insert_at("@ASTI_DATA@");
    WriteAstInspectorData(out, root, source, name);
    insert_at("@ASTI_SCRIPT@");
    out << AstiScript << shell;
}

}  // namespace

std::error_code WriteAstInspector(
    const std::filesystem::path& output,
    const IrNode*                root,
    std::string_view             source,
    std::string_view             source_name) {
    if (output.empty()) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    if (output.has_parent_path()) {
        std::error_code error;
        std::filesystem::create_directories(output.parent_path(), error);
        if (error) {
            return error;
        }
    }
    std::ofstream out(output, std::ios::binary);
    if (!out) {
        return std::make_error_code(std::io_errc::stream);
    }
    out.imbue(std::locale::classic());
    AstiWritePage(out, root, source, source_name);
    out.close();
    return out ? std::error_code{} : std::make_error_code(std::io_errc::stream);
}

}  // namespace GLSL
