/**
 * @file sp-documentation.h
 * @brief Reparse JavaScript documentation using the same type grammar and arena.
 */

#ifndef TSCC_PARSER_SP_DOCUMENTATION_H
#define TSCC_PARSER_SP_DOCUMENTATION_H

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief One comment tag with borrowed names, absolute byte ranges and optional type text.
 */
struct DocTag {
    /**
     * @brief Tag keyword, referenced binding and optional type expression.
     */
    std::string_view kind_, name_, type_, parameters_;

    /**
     * @brief Tag and containing comment boundaries in source bytes.
     */
    size_t comment_ = 0;

    size_t first_ = 0, last_ = 0;

    /**
     * @brief Brackets surrounding the name mark an optional binding.
     */
    bool optional_ = false;

    /**
     * @brief Nonempty prose following a parameter or property.
     */
    bool described_ = false;

    /**
     * @brief The type tag belongs to a preceding typedef in the same comment.
     */
    bool consumed_ = false;
};

/**
 * @brief Attach documentation types without copying source text or retaining a second cursor.
 */
class Documentation {
public:

    /**
     * @brief Borrow the outer parser and locate the trivia before the documented token.
     * @param parser Parser owning the target tree.
     * @param index Token following the comment.
     * @param leadingOnly Exclude comments trailing a previous statement or member.
     */
    Documentation(Parser& parser, size_t index, bool leadingOnly = false);

    /**
     * @brief Check whether a documentation block belongs to this declaration.
     * @return True for a leading documentation comment, including one without tags.
     */
    [[nodiscard]] bool HasComment() const noexcept {
        return has_comment_;
    }

    /**
     * @brief Attach type tags and append synthesized aliases in statement order.
     * @param owner Documented declaration, expression or EOF.
     * @param list Optional statement list or class receiving overload declarations.
     * @param member Permit class member modifiers in this context.
     */
    void Apply(Node& owner, Node* list = nullptr, bool member = false);

    /**
     * @brief Reparse a cast in front of a parenthesized JavaScript expression.
     * @param expression Parenthesized expression.
     * @return Original node or a replacement with a typed operand.
     */
    Node* Cast(Node* expression);

private:

    /**
     * @brief A nontrailing documentation block precedes the declaration.
     */
    bool has_comment_ = false;

    /**
     * @brief Borrowed source, trivia byte bounds and matching UTF-16 position.
     */
    Parser&          parser_;
    std::string_view source_;
    size_t           first_, limit_, position_;

    /**
     * @brief Inline scratch space for the current comment's tags and type tokens.
     */
    std::byte                           buffer_[2048];
    std::pmr::monotonic_buffer_resource pool_{buffer_, sizeof(buffer_)};
    std::pmr::vector<DocTag>            tags_{&pool_};

    /**
     * @brief Decode tags in one delimited comment.
     * @param begin First byte after the opening delimiter.
     * @param end First byte of the closing delimiter.
     */
    void Tags(size_t begin, size_t end);

    /**
     * @brief Convert a byte boundary in the current comment to an absolute UTF-16 position.
     * @param byte Boundary in the source.
     * @return Offset in UTF-16 code units.
     */
    size_t Position(size_t byte) const;

    /**
     * @brief Construct a source-backed synthetic node.
     * @param kind Syntax category.
     * @param begin First source byte.
     * @param end Exclusive source byte.
     * @return Arena-owned detached node.
     */
    Node* Make(Kind kind, size_t begin, size_t end);

    /**
     * @brief Reparse the braced type of a documentation tag.
     * @param text Source slice excluding braces.
     * @return Detached type or null when the tag has no type.
     */
    Node* Type(std::string_view text);

    /**
     * @brief Attach a JSDoc assertion around a detached operand.
     * @param operand Expression owned by the program arena.
     * @param tag Nonempty type or satisfies tag.
     * @return Detached assertion with the original expression range.
     */
    Node* Assertion(Node* operand, const DocTag& tag);

    /**
     * @brief Tokenize an embedded source slice and rebase its coordinates.
     * @param text Borrowed slice.
     * @return Temporary tokens in the comment pool.
     */
    std::pmr::vector<Token> Tokens(std::string_view text);

    /**
     * @brief Reparse an import tag as a type-only JavaScript import.
     * @param tag Import tag with source bounds.
     * @return Detached import declaration.
     */
    Node* Import(const DocTag& tag);

    /**
     * @brief Wrap a qualified typedef in nested exported namespaces.
     * @param alias Completed alias declaration.
     * @param name Qualified tag name.
     * @return Outermost namespace or the simple alias.
     */
    Node* Qualify(Node* alias, std::string_view name);

    /**
     * @brief Reparse the simple or final qualified name in a tag.
     * @param text Nonempty borrowed name.
     * @return Detached identifier.
     */
    Node* Name(std::string_view text);

    /**
     * @brief Build a structural type from property or dotted parameter tags.
     * @param index Index of the tag introducing the object.
     * @return Detached type, including the ordinary annotation if there are no properties.
     */
    Node* Object(size_t index);

    /**
     * @brief Create a statement for a named typedef.
     * @param index Index of the typedef tag.
     * @return Detached alias statement.
     */
    Node* Alias(size_t index);

    /**
     * @brief Construct the callable type described by a callback tag.
     * @param index Index of the callback.
     * @return Detached function type.
     */
    Node* Callback(size_t index);

    /**
     * @brief Attach a callback or overload signature after its name.
     * @param index Tag introducing the signature.
     * @param owner Signature owner.
     * @param overload Whether the owner is an overload declaration.
     */
    void Callable(size_t index, Node& owner, bool overload);

    /**
     * @brief Synthesize an overload from the implementation name and documentation.
     * @param index Index of the overload tag.
     * @param owner Implementation declaration.
     * @param list Enclosing declaration list.
     */
    void Overload(size_t index, const Node& owner, Node& list);

    /**
     * @brief Attach documented base arguments and implemented interfaces.
     * @param owner Class receiving the annotations.
     * @param first Initial tag associated with this declaration.
     */
    void Heritage(Node& owner, size_t first);

    /**
     * @brief Insert template parameters before the first ordinary parameter or member.
     * @param owner Documented declaration.
     * @param begin First template candidate.
     * @param end Exclusive last template candidate.
     */
    void Templates(Node& owner, size_t begin, size_t end);

    /**
     * @brief Attach parameter and result types to a callable.
     * @param owner Parsed callable.
     * @param first First tag after a callback declaration.
     */
    void Signature(Node& owner, size_t first);
};

}

#endif
