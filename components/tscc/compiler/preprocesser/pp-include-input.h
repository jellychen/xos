/**
 * @file pp-include-input.h
 * @brief Presents include contents and line-control wrappers as one input source.
 */

#ifndef TSCC_PP_INCLUDE_INPUT_H
#define TSCC_PP_INCLUDE_INPUT_H

#include "pp-string-input.h"

namespace XOS::TSCC::PP {

/**
 * @brief Presents include contents and line-control wrappers as one input source.
 */
class TPPContext::TokenizableIncludeFile : public TInput {
public:

    /**
     * @brief Copies include wrappers and borrows include text for a three-part source scanner.
     *
     * @param startLoc Borrowed logical source location used for initialization or diagnostics.
     * @param prologue Source text copied before the borrowed include contents.
     * @param includedFile Non-null include result; released through the includer when this input is
     * removed.
     * @param epilogue Source text copied after the borrowed include contents.
     * @param pp Non-null borrowed preprocessing context that owns the surrounding input stack.
     */
    TokenizableIncludeFile(
        const TSourceLoc&                 startLoc,
        const std::string&                prologue,
        TShader::Includer::IncludeResult* includedFile,
        const std::string&                epilogue,
        TPPContext*                       pp)
        : TInput(pp),
          prologue_(prologue),
          epilogue_(epilogue),
          included_file_(includedFile),
          scanner_(3, strings_, lengths_, nullptr, 0, 0, true),
          prev_scanner_(nullptr),
          string_input_(pp, scanner_) {
        strings_[0] = prologue_.data();
        strings_[1] = included_file_->header_data_;
        strings_[2] = epilogue_.data();

        lengths_[0] = prologue_.size();
        lengths_[1] = included_file_->header_length_;
        lengths_[2] = epilogue_.size();

        scanner_.SetLine(startLoc.line_);
        scanner_.SetString(startLoc.string_);

        scanner_.SetFile(startLoc.GetFilenameStr(), 0);
        scanner_.SetFile(startLoc.GetFilenameStr(), 1);
        scanner_.SetFile(startLoc.GetFilenameStr(), 2);
    }

    /**
     * @brief Scans one token through the include wrapper source scanner.
     *
     * @param t Non-null token storage read and updated with spelling, payload, spacing and source
     * location as scanning proceeds.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int Scan(TPpToken* t) override {
        return string_input_.Scan(t);
    }

    /**
     * @brief Reads a source character through the active input implementation.
     *
     * @return Unsigned source character code, or EndOfInput when no character remains.
     */
    int Getch() override {
        return string_input_.Getch();
    }

    /**
     * @brief Pushes back one character through the active input implementation.
     */
    void Ungetch() override {
        string_input_.Ungetch();
    }

    /**
     * @brief Initializes state when an input source becomes active.
     */
    void NotifyActivated() override {
        prev_scanner_ = pp_->parse_context_.GetScanner();
        pp_->parse_context_.SetScanner(&scanner_);
        pp_->Push_include(included_file_);
    }

    /**
     * @brief Restores host state and releases resources when an input source is removed.
     */
    void NotifyDeleted() override {
        pp_->Pop_include();
        pp_->parse_context_.SetScanner(prev_scanner_);
    }

private:

    /**
     * @brief Disables assignment through an inaccessible declaration with no implementation.
     *
     * @param other Existing object referenced by the copy or assignment operation.
     * @return Reference to the assigned object; this inaccessible declaration has no definition.
     */
    TokenizableIncludeFile& operator=(const TokenizableIncludeFile& other);

    /**
     * @brief Owned line-control text emitted before the included source.
     */
    const std::string prologue_;

    /**
     * @brief Owned line-control text restoring the enclosing source after the include.
     */
    const std::string epilogue_;

    /**
     * @brief Include result retained until this input is removed from the context.
     */
    TShader::Includer::IncludeResult* included_file_;

    /**
     * @brief Borrowed pointers into the two owned wrapper strings and the include result buffer.
     */
    const char* strings_[3];

    /**
     * @brief Byte lengths corresponding to the three entries in strings_.
     */
    size_t lengths_[3];

    /**
     * @brief Owned scanner over the prologue, borrowed include contents and epilogue.
     */
    TInputScanner scanner_;

    /**
     * @brief Borrowed enclosing scanner restored when this input is removed.
     */
    TInputScanner* prev_scanner_;

    /**
     * @brief Character and token scanner for the combined include source strings.
     */
    TStringInput string_input_;
};

}  // namespace XOS::TSCC::PP

#endif
