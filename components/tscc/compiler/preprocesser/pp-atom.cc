/**
 * @file pp-atom.cc
 * @brief Pairs a reserved spelling with its fixed preprocessing atom identifier.
 */

#include <cassert>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <new>

#include "pp-internal.h"
#include "pp-tokens.h"

namespace {

using namespace XOS::TSCC::PP;

/**
 * @brief Pairs a reserved spelling with its fixed preprocessing atom identifier.
 */
struct AtomToken {
    /**
     * @brief Numeric atom identifier paired with this spelling.
     */
    int val_;

    /**
     * @brief NUL-terminated spelling paired with this atom identifier.
     */
    const char* str_;
};

/**
 * @brief Single-byte atoms with stable NUL terminators.
 */
constexpr std::string_view kSingleAtoms[] = {
    "~", "!", "%", "^", "&", "*", "(", ")", "-", "+", "=", "|", ",",
    ".", "<", ">", "/", "?", ";", ":", "[", "]", "{", "}", "#", "\\",
};

/**
 * @brief Stable spelling of an unassigned atom slot.
 */
constexpr std::string_view kBadToken = "<bad token>";

/**
 * @brief Reserved spellings paired with their fixed preprocessing atom identifiers.
 */
const AtomToken tokens[] = {

    {   PP_ATOM_ADD_ASSIGN,            "+="},
    {   PP_ATOM_SUB_ASSIGN,            "-="},
    {   PP_ATOM_MUL_ASSIGN,            "*="},
    {   PP_ATOM_DIV_ASSIGN,            "/="},
    {   PP_ATOM_MOD_ASSIGN,            "%="},

    {        PP_ATOM_RIGHT,            ">>"},
    {         PP_ATOM_LEFT,            "<<"},
    {          PP_ATOM_AND,            "&&"},
    {           PP_ATOM_OR,            "||"},
    {          PP_ATOM_XOR,            "^^"},

    { PP_ATOM_RIGHT_ASSIGN,           ">>="},
    {  PP_ATOM_LEFT_ASSIGN,           "<<="},
    {   PP_ATOM_AND_ASSIGN,            "&="},
    {    PP_ATOM_OR_ASSIGN,            "|="},
    {   PP_ATOM_XOR_ASSIGN,            "^="},

    {           PP_ATOM_EQ,            "=="},
    {           PP_ATOM_NE,            "!="},
    {           PP_ATOM_GE,            ">="},
    {           PP_ATOM_LE,            "<="},

    {    PP_ATOM_DECREMENT,            "--"},
    {    PP_ATOM_INCREMENT,            "++"},

    {  PP_ATOM_COLON_COLON,            "::"},

    {       PP_ATOM_DEFINE,        "define"},
    {        PP_ATOM_UNDEF,         "undef"},
    {           PP_ATOM_IF,            "if"},
    {         PP_ATOM_ELIF,          "elif"},
    {         PP_ATOM_ELSE,          "else"},
    {        PP_ATOM_ENDIF,         "endif"},
    {        PP_ATOM_IFDEF,         "ifdef"},
    {       PP_ATOM_IFNDEF,        "ifndef"},
    {         PP_ATOM_LINE,          "line"},
    {       PP_ATOM_PRAGMA,        "pragma"},
    {        PP_ATOM_ERROR,         "error"},

    {      PP_ATOM_VERSION,       "version"},
    {         PP_ATOM_CORE,          "core"},
    {PP_ATOM_COMPATIBILITY, "compatibility"},
    {           PP_ATOM_ES,            "es"},
    {    PP_ATOM_EXTENSION,     "extension"},

    {   PP_ATOM_LINE_MACRO,      "__LINE__"},
    {   PP_ATOM_FILE_MACRO,      "__FILE__"},
    {PP_ATOM_VERSION_MACRO,   "__VERSION__"},

    {      PP_ATOM_INCLUDE,       "include"},
};

}  // namespace

namespace XOS::TSCC::PP {

/**
 * @brief Registers directive and built-in spellings in the initial atom table.
 */
TStringAtomMap::TStringAtomMap() : string_map_(PP_ATOM_LAST, &kBadToken), next_atom_(PP_ATOM_LAST) {
    atom_map_.reserve(std::size(kSingleAtoms) + std::size(tokens));
    for (const auto s : kSingleAtoms) {
        AddAtomFixed(s, s.front());
    }
    for (const auto& token : tokens) {
        AddAtomFixed(token.str_, token.val_);
    }
}

/**
 * @brief Copies only new spellings into the current table's pool.
 * @param s Spelling borrowed for lookup and copied if it is new.
 * @return Existing or newly assigned atom.
 */
int TStringAtomMap::GetAddAtom(std::string_view s) {
    if (const int atom = GetAtom(s); atom != 0) {
        return atom;
    }

    auto& pool = atom_map_.get_allocator().GetAllocator();
    auto* text = static_cast<char*>(pool.Allocate(s.size() + 1));
    if (text == nullptr) {
        throw std::bad_alloc();
    }
    if (!s.empty()) {
        std::memcpy(text, s.data(), s.size());
    }
    text[s.size()] = '\0';
    AddAtomFixed(std::string_view(text, s.size()), next_atom_);
    return next_atom_++;
}

/**
 * @brief Registers a stable spelling in both lookup directions.
 * @param s NUL-terminated view owned by static storage or the current pool.
 * @param atom Fixed or freshly allocated identifier.
 */
void TStringAtomMap::AddAtomFixed(std::string_view s, int atom) {
    if (static_cast<std::size_t>(atom) >= string_map_.size()) {
        string_map_.resize(static_cast<std::size_t>(atom) + 100, &kBadToken);
    }
    const auto it     = atom_map_.emplace(s, atom).first;
    string_map_[atom] = &it->first;
}

}  // namespace XOS::TSCC::PP
